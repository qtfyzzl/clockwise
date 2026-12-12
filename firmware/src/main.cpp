#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <SPIFFS.h>

// Commons
#include <WiFiController.h>
#include <CWDateTime.h>
#include <CWPreferences.h>
#include <CWWebServer.h>
#include <DisplayControlLogic.h>
#include <StatusController.h>
#include <picopixel.h>
#include <ArduinoOTA.h>   // 命令行空中升级（pio run -t upload --upload-port <ip>）
#include <esp_ota_ops.h>   // 查询当前运行分区，验证 OTA 是否真的切换了 app 分区

// 本工程内聚模块
#include "ClockfaceManager.h"
#include "OfflineClock.h"
#include "TimeStore.h"
#include "CrashGuard.h"

#define ESP32_LED_BUILTIN 2

MatrixPanel_I2S_DMA *dma_display = nullptr;
ClockfaceManager clockfaces;

// 主题若自行管理亮度（例如自适应主题要按环境光切换布局+亮度），
// 会在 setup() 里把它置 true，主循环的自动亮度就不再插手，避免两处抢写亮度寄存器。
bool g_themeControlsBrightness = false;

WiFiController wifi;
CWDateTime cwDateTime;

bool autoBrightEnabled = false;
unsigned long autoBrightMillis = 0;
cw::AutoBrightnessController autoBrightCtrl;
cw::NightStrategyStateMachine nightFsm;
bool nightForcedLedOff = false;

void displaySetup(bool swapBlueGreen, bool swapBlueRed, uint8_t displayBright, uint8_t displayRotation, uint8_t driver, uint32_t i2cSpeed, uint8_t E_pin)
{
  HUB75_I2S_CFG mxconfig(64, 64, 1);

  if (swapBlueGreen)
  {
    // Swap Blue and Green pins because the panel is RBG instead of RGB.
    mxconfig.gpio.b1 = 26;
    mxconfig.gpio.b2 = 12;
    mxconfig.gpio.g1 = 27;
    mxconfig.gpio.g2 = 13;
  }

  if (swapBlueRed)
  {
    // Swap Blue and Red pins.
    mxconfig.gpio.b1 = 25;
    mxconfig.gpio.b2 = 14;
    mxconfig.gpio.r1 = 27;
    mxconfig.gpio.r2 = 13;
  }

  mxconfig.gpio.e = E_pin;
  mxconfig.clkphase = false;

  if (cw::isValidDriver(driver))
  {
    mxconfig.driver = static_cast<HUB75_I2S_CFG::shift_driver>(driver);
  }
  else
  {
    Serial.printf("[ERROR] Invalid driver from config:%u\n", (unsigned)driver);
  }

  if (cw::isValidI2SSpeed(i2cSpeed))
  {
    mxconfig.i2sspeed = static_cast<HUB75_I2S_CFG::clk_speed>(i2cSpeed);
  }
  else
  {
    Serial.printf("[ERROR] Invalid I2S speed from config:%lu\n", (unsigned long)i2cSpeed);
  }

  // Display Setup
  dma_display = new MatrixPanel_I2S_DMA(mxconfig);
  dma_display->begin();
  dma_display->setBrightness8(displayBright);
  dma_display->clearScreen();
  dma_display->setRotation(displayRotation);
}

// 自动亮度：房间越暗 → 屏幕越暗，房间越亮 → 屏幕越亮。
// 核心计算与迟滞逻辑位于 cw::AutoBrightnessController（可原生单测）。
void automaticBrightControl()
{
  if (g_themeControlsBrightness || !autoBrightEnabled || nightForcedLedOff)
    return;

  if (millis() - autoBrightMillis <= 3000)
    return;

  autoBrightMillis = millis();

  ClockwiseParams *params = ClockwiseParams::getInstance();
  const int16_t raw = (int16_t)analogRead(params->ldrPin);

  uint8_t bright = 0;
  if (autoBrightCtrl.evaluate(raw, params->autoBrightMin, params->autoBrightMax,
                              params->displayBright, bright))
  {
    dma_display->setBrightness8(bright);
  }
}

// ---------------- 夜间策略 ----------------
// 返回 true 表示「夜间策略接管了显示」，调用方应跳过正常渲染。
// 迟滞与 5 秒防抖逻辑位于 cw::NightStrategyStateMachine（可原生单测）。
static bool applyNightStrategy()
{
  ClockwiseParams *p = ClockwiseParams::getInstance();
  const int16_t raw = (int16_t)analogRead(p->ldrPin);
  const cw::NightAction action = nightFsm.update(p->nightMode, raw, p->nightLdrThreshold, millis());

  if (action == cw::NightAction::EnterNight)
  {
    Serial.printf("[Night] 进入夜间（LDR=%d，阈值 %u，模式 %u）\n",
                  raw, p->nightLdrThreshold, p->nightMode);
  }
  else if (action == cw::NightAction::ExitNight)
  {
    Serial.printf("[Night] 离开夜间（LDR=%d，阈值 %u，模式 %u）\n",
                  raw, p->nightLdrThreshold, p->nightMode);
    nightForcedLedOff = false;
    dma_display->setBrightness8(p->displayBright);
    autoBrightCtrl.invalidate();
    // 离开夜间时重建 clockface，恢复 clearScreen() 清掉的静态背景
    ClockwiseWebServer::getInstance()->pendingRebuild = true;
  }

  if (!nightFsm.inNight())
  {
    nightForcedLedOff = false;
    return false;
  }

  if (p->nightMode == 1)
  {
    nightForcedLedOff = true;
    dma_display->setBrightness8(0);
    return true;
  }

  if (nightForcedLedOff)
  {
    // 从模式 1 切到模式 2 时恢复显示亮度
    nightForcedLedOff = false;
    dma_display->setBrightness8(p->displayBright);
    autoBrightCtrl.invalidate();
  }

  if (p->nightMode == 2)
  {
    // 超大时钟：每秒重画一次 7 段大数字（频率太高会让 clearScreen 到重画间出现全黑闪烁）
    static unsigned long lastNightDraw = 0;
    if (millis() - lastNightDraw >= 1000)
    {
      lastNightDraw = millis();
      offline_clock::draw(dma_display, false); // 只画时间，不画 "no wifi"
    }
    return true;
  }

  return false;
}

// ---------------- 离线兜底与重连 ----------------
#define OFFLINE_AFTER_MS 20000UL

static bool offlineActive = false;
static unsigned long offlineLastDraw = 0;

static const unsigned long WIFI_RETRY_INTERVAL_MS = 60000UL;
static unsigned long lastWifiRetry = 0;
static uint16_t wifiRetryCount = 0;

static void retryWiFiIfOffline()
{
  // 配网状态机运行期间由状态机独占 WiFi，避免抢切模式导致 AP 扫描不到 WiFi
  if (wifi.setupFsm.isSettingUp())
    return;

  if (WiFi.status() == WL_CONNECTED)
    return;

  const String ssid = ClockwiseParams::getInstance()->wifiSsid;
  if (ssid.length() == 0)
    return;

  if (lastWifiRetry != 0 && millis() - lastWifiRetry < WIFI_RETRY_INTERVAL_MS)
    return;
  lastWifiRetry = millis();

  const wifi_mode_t m = WiFi.getMode();
  if (m != WIFI_AP_STA && m != WIFI_STA)
    WiFi.mode(WIFI_AP_STA);

  wifiRetryCount++;
  Serial.printf("[WiFi] 第 %u 次重连（每 60 秒一次）: %s\n", wifiRetryCount, ssid.c_str());
  WiFi.begin(ssid.c_str(), ClockwiseParams::getInstance()->wifiPwd.c_str());
}

// ---------------- 自动换盘 ----------------
static String lastRotateDay = "";

static void checkAutoRotate()
{
  if (!ClockwiseParams::getInstance()->autoRotate)
    return;

  // 只在 00:00 这一分钟内触发
  if (cwDateTime.getHour() != 0 || cwDateTime.getMinute() != 0)
    return;

  // 用 "YYYYMMDD" 去重（不能用 ezTime 的 "z"，那代表时区缩写如 CST）
  const String today = cwDateTime.getFormattedTime("Ymd");
  if (today == lastRotateDay)
    return;
  lastRotateDay = today;

  if (!ClockwiseWebServer::rotateToNextTheme())
  {
    Serial.println("[App] 自动换盘：闪存里没有其它本地主题");
    return;
  }

  Serial.println("[App] 自动换盘完成，热切换中（无需重启）");
  ClockwiseWebServer::getInstance()->pendingCanvasReload = true;
}

void setup()
{
  Serial.begin(115200);
  pinMode(ESP32_LED_BUILTIN, OUTPUT);

  const esp_partition_t *running = esp_ota_get_running_partition();
  Serial.printf("[Boot] 运行分区: %s (地址 0x%06X)\n",
                running ? running->label : "?",
                running ? (unsigned)running->address : 0);

  StatusController::getInstance()->blink_led(2, 50);

  // false: 挂载失败不自动格式化，避免偶发掉电清空用户主题
  if (!SPIFFS.begin(false))
  {
    Serial.println("[FS] SPIFFS 挂载失败（未自动格式化，避免清空已有主题）");
    Serial.println("[FS] 如需重建，请在设置页点「格式化存储」，或调 POST /fs-format");
  }
  else
  {
    Serial.printf("[FS] SPIFFS 就绪 总 %u 字节, 已用 %u 字节\n",
                  (unsigned)SPIFFS.totalBytes(), (unsigned)SPIFFS.usedBytes());
  }

  ClockwiseParams *params = ClockwiseParams::getInstance();
  params->load();

  // 防卡死：连续崩溃达阈值自动回退到 native-mario
  crashguard::detectCrash();

  // 尽早恢复时间：没有网络时离线页面也能走时
  time_store::restore();

  pinMode(params->ldrPin, INPUT);

  displaySetup(params->swapBlueGreen, params->swapBlueRed, params->displayBright,
               params->displayRotation, params->driver, params->i2cSpeed, params->E_pin);
  clockfaces.createInitial(params->clockfaceEngine, dma_display);

  autoBrightEnabled = (params->autoBrightMax > 0);

  StatusController::getInstance()->clockwiseLogo();
  delay(400);

  StatusController::getInstance()->wifiConnecting();
  wifi.begin(); // non-blocking; provisioning continues in loop()
}

// 开机把 IP 显示到主题接管为止（不阻塞主循环）
void showIpSplash()
{
  const String ipStr = WiFi.localIP().toString();

  dma_display->fillRect(0, 0, 64, 64, 0);

  dma_display->setFont(&Picopixel);
  dma_display->setTextColor(0xF800);
  dma_display->setCursor(25, 6);
  dma_display->print("WiFi");
  dma_display->setFont();

  // 选能让较长一行最短的分割点，保证默认 5x7 字体不超出 64px 屏幕
  const int ipLen = (int)ipStr.length();
  int cut = -1, best = 999;
  for (int i = 0; i < ipLen; i++)
  {
    if (ipStr.charAt(i) != '.')
      continue;
    const int m = (i + 1 > ipLen - i - 1) ? (i + 1) : (ipLen - i - 1);
    if (m < best)
    {
      best = m;
      cut = i;
    }
  }
  if (cut < 0)
    cut = ipLen;

  const String l1 = ipStr.substring(0, cut + 1);
  const String l2 = ipStr.substring(cut + 1);

  dma_display->setTextColor(0xFFFF);
  dma_display->setTextSize(1);
  dma_display->setCursor((64 - (int)l1.length() * 6) / 2, 18);
  dma_display->print(l1);
  dma_display->setCursor((64 - (int)l2.length() * 6) / 2, 28);
  dma_display->print(l2);

  dma_display->setFont(&Picopixel);
  dma_display->setTextColor(0x0659);
  const char *hint = "settings";
  dma_display->setCursor((64 - (int)strlen(hint) * 4) / 2, 48);
  dma_display->print(hint);
  dma_display->setFont();
}

static void ensureCanvasFileExists()
{
  ClockwiseParams *p = ClockwiseParams::getInstance();
  const String path = "/" + p->canvasFile + ".json";

  if (p->canvasFile.length() > 0 && SPIFFS.exists(path))
    return;

  const String fallback = ClockwiseWebServer::firstLocalTheme();
  Serial.printf("[Canvas] 主题 '%s' 的本地文件不存在，回退到 '%s'\n",
                p->canvasFile.c_str(),
                fallback.length() ? fallback.c_str() : "(无)");

  if (fallback.length() == 0)
    return;

  p->canvasFile = fallback;
  p->save();
}

static void setupOTA()
{
  ArduinoOTA.setHostname("clockwise");
  ArduinoOTA.onStart([]() { Serial.println("[OTA] 开始接收固件"); });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    if (total) Serial.printf("[OTA] %u%%\r", done * 100 / total);
  });
  ArduinoOTA.onEnd([]() { Serial.println("\n[OTA] 完成，重启中"); });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("\n[OTA] 失败 code=%u\n", (unsigned)e);
  });

  ArduinoOTA.begin();
  Serial.printf("[OTA] 就绪，主机名 clockwise.local，IP %s\n",
                WiFi.localIP().toString().c_str());
}

void onNetworkReady()
{
  StatusController::getInstance()->ntpConnecting();
  ClockwiseParams *params = ClockwiseParams::getInstance();
  cwDateTime.begin(params->timeZone.c_str(),
                   params->use24hFormat,
                   params->ntpServer.c_str(),
                   params->manualPosix.c_str());

  showIpSplash();
  // 注意：这里绝不能 delay() 阻塞主循环，否则 handleHttpRequest() 无法响应刚连上的用户。

  Serial.printf("[HEAP] 主题接管前 free=%u maxAlloc=%u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());

  ensureCanvasFileExists();
  clockfaces.setupInitial(dma_display, &cwDateTime);

  setupOTA();

  Serial.printf("[WiFi] RSSI=%d dBm  信道=%ld  省电模式=%d\n",
                WiFi.RSSI(), (long)WiFi.channel(), (int)WiFi.getSleep());

  Serial.printf("[HEAP] 主题加载后 free=%u maxAlloc=%u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
}

void loop()
{
  if (wifi.update()) // also services Improv Serial on every pass
  {
    onNetworkReady();
  }

  if (wifi.isConnected())
  {
    ClockwiseWebServer::getInstance()->handleHttpRequest();
    ArduinoOTA.handle();
    ezt::events();
  }

  clockfaces.processPending(dma_display, &cwDateTime);

  if (wifi.connectionSucessfulOnce)
  {
    if (!applyNightStrategy())
    {
      clockfaces.update();
    }
    checkAutoRotate();
  }
  else
  {
    retryWiFiIfOffline();

    if (!offlineActive && millis() > OFFLINE_AFTER_MS)
    {
      offlineActive = true;
      Serial.println("[App] 网络 20 秒未就绪，进入离线显示");
    }
    if (offlineActive && (millis() - offlineLastDraw > 1000))
    {
      offlineLastDraw = millis();
      offline_clock::draw(dma_display);
    }
  }

  automaticBrightControl();
  time_store::saveIfDue();
  crashguard::markStable();
}

