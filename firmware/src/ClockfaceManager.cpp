#include "ClockfaceManager.h"

#include <new>
#include <CWPreferences.h>
#include <CWWebServer.h>

#include "MarioClockface.h"
#include "PacmanClockface.h"
#include "CanvasClockface.h"

const char *ENGINE_NATIVE_MARIO = "native-mario";
const char *ENGINE_NATIVE_PACMAN = "native-pacman";
const char *ENGINE_CANVAS = "canvas";

ClockfaceManager::~ClockfaceManager()
{
  delete clockface_;
  clockface_ = nullptr;
}

const char *ClockfaceManager::engineClockfaceId(const String &engine)
{
  if (engine == ENGINE_NATIVE_MARIO) return "cw-cf-0x01";
  if (engine == ENGINE_NATIVE_PACMAN) return "cw-cf-0x05";
  return "cw-cf-0x07"; // 其余一律走 Canvas
}

const char *ClockfaceManager::catalog()
{
  return "canvas|画布模式（Canvas）\n"
         "native-mario|Mario（原生）\n"
         "native-pacman|吃豆人（原生）\n";
}

IClockface *ClockfaceManager::instantiate(const String &engine, Adafruit_GFX *display)
{
  if (engine == ENGINE_NATIVE_MARIO)
    return new MarioClockface(display);
  if (engine == ENGINE_NATIVE_PACMAN)
    return new PacmanClockface(display);
  return new CanvasClockface(display);
}

// 主题 setup 的隔离包装：捕获 C++ 异常（如 new PNG() 时 std::bad_alloc）。
// ESP32 的硬件 panic（空指针/堆越界）不会抛异常，靠 crashguard::detectCrash() 兜底。
bool ClockfaceManager::setupSafely(IClockface *cf, CWDateTime *dt)
{
  try
  {
    cf->setup(dt);
    return true;
  }
  catch (const std::bad_alloc &)
  {
    Serial.println("[App] 主题 setup 堆耗尽（bad_alloc），降级到原生时钟");
    return false;
  }
  catch (...)
  {
    Serial.println("[App] 主题 setup 抛出异常，降级到原生时钟");
    return false;
  }
}

void ClockfaceManager::createInitial(const String &engine, MatrixPanel_I2S_DMA *display)
{
  delete clockface_;
  clockface_ = instantiate(engine, display);

  ClockwiseWebServer *ws = ClockwiseWebServer::getInstance();
  ws->clockfaceName = engineClockfaceId(engine);
  ws->engineCatalog = catalog();
  Serial.printf("[App] 主题引擎: %s（对应 %s）\n", engine.c_str(), ws->clockfaceName);
}

void ClockfaceManager::setupInitial(MatrixPanel_I2S_DMA *display, CWDateTime *dt)
{
  if (!clockface_)
    clockface_ = instantiate(ENGINE_NATIVE_MARIO, display);

  if (!setupSafely(clockface_, dt))
  {
    delete clockface_;
    clockface_ = instantiate(ENGINE_NATIVE_MARIO, display);
    ClockwiseParams::getInstance()->clockfaceEngine = ENGINE_NATIVE_MARIO;
    ClockwiseWebServer::getInstance()->clockfaceName = engineClockfaceId(ENGINE_NATIVE_MARIO);
    clockface_->setup(dt);
  }
}

void ClockfaceManager::switchEngine(const String &engine, MatrixPanel_I2S_DMA *display, CWDateTime *dt)
{
  ClockwiseParams *params = ClockwiseParams::getInstance();
  Serial.printf("[App] 热切换表盘: %s -> %s\n",
                params->clockfaceEngine.c_str(), engine.c_str());

  if (clockface_)
  {
    delete clockface_;
    clockface_ = nullptr;
  }

  // 物理清屏：抹掉旧表盘残留像素（尤其受 rotation 影响的全屏图形）
  display->clearScreen();

  clockface_ = instantiate(engine, display);
  if (setupSafely(clockface_, dt))
  {
    params->clockfaceEngine = engine;
    params->save();
    ClockwiseWebServer::getInstance()->clockfaceName = engineClockfaceId(engine);
    Serial.printf("[App] 表盘已切换为 %s（无需重启）\n", engine.c_str());
  }
  else
  {
    delete clockface_;
    clockface_ = instantiate(ENGINE_NATIVE_MARIO, display);
    params->clockfaceEngine = ENGINE_NATIVE_MARIO;
    params->save();
    ClockwiseWebServer::getInstance()->clockfaceName = engineClockfaceId(ENGINE_NATIVE_MARIO);
    clockface_->setup(dt);
    Serial.println("[App] 热切换失败，降级到 native-mario");
  }
}

void ClockfaceManager::processPending(MatrixPanel_I2S_DMA *display, CWDateTime *dt)
{
  ClockwiseWebServer *ws = ClockwiseWebServer::getInstance();
  ClockwiseParams *params = ClockwiseParams::getInstance();

  if (ws->pendingRebuild)
  {
    ws->pendingRebuild = false;
    switchEngine(params->clockfaceEngine, display, dt);
  }

  if (ws->pendingCanvasReload)
  {
    ws->pendingCanvasReload = false;
    if (params->clockfaceEngine == ENGINE_CANVAS)
      switchEngine(ENGINE_CANVAS, display, dt);
  }

  if (ws->pendingEngine.length() > 0)
  {
    const String target = ws->pendingEngine;
    ws->pendingEngine = ""; // 先清，避免切换失败时死循环
    if (target != params->clockfaceEngine)
      switchEngine(target, display, dt);
  }
}

void ClockfaceManager::update()
{
  if (clockface_)
    clockface_->update();
}
