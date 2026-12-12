# Clockwise 定制固件 — 项目移交说明（给 Gemini）

> 本文档是给接手本项目的新 AI 助手（Gemini）的入口说明。读完本文 + 第 7 节的关键结论，就能避开大部分历史踩过的坑，直接开始干活。

---

## 1. 项目是什么

**一个 ESP32 + 64×64 HUB75 点阵 LED 挂钟的固件**，fork 自开源项目 [jnthas/clockwise](https://github.com/jnthas/clockwise)（上游停在 1.4.4），在此基础上做了大量本地深度定制。

- **仓库地址**：`https://github.com/qtfyzzl/clockwise.git`
- **当前固件版本**：`1.6.7`（见 `firmware/platformio.ini` 的 `CW_FW_VERSION`）
- **协议**：MIT

**一句话概括定制内容**：中文设置页、双引擎（Canvas JSON 解释器 + 原生 Mario/Pacman）、主题存设备 SPIFFS 本地加载（不依赖网络）、OTA 空中升级、自动换盘、夜间省电策略、离线兜底。

---

## 2. 硬件

| 项 | 值 |
|---|---|
| 主控 | ESP32-D0WD-V3 |
| 面板 | **P3** 全彩 64×64，HUB75E，1:32 扫描（也兼容标准 HUB75） |
| 光敏电阻 | GL5539 + 10K 分压，接 **GPIO35**（实测暗≈40，亮≈3700） |
| 供电 | 面板独立 5V/3A，与 ESP32 共地 |

**面板接线（64×64 HUB75）**：

| 面板针脚 | ESP32 GPIO |
|---|---|
| R1 G1 B1 | 25 26 27 |
| R2 G2 B2 | 14 12 13 |
| A B C D | 23 19 5 17 |
| **E** | **18**（必须接，否则只亮一半） |
| CLK / LAT / OE | 16 / 4 / 15 |

> 引脚在 `firmware/src/main.cpp` 的 `displaySetup()` 里定义。

---

## 3. 代码结构（重点看这几个目录）

```
clockwise/
├── firmware/
│   ├── platformio.ini            # 编译配置 + 版本号
│   ├── src/main.cpp              # 入口：硬件初始化、网络/夜间/离线/OTA 调度
│   ├── src/ClockfaceManager.*    # 引擎注册清单、安全创建、异常降级与热切换
│   ├── src/OfflineClock.cpp/.h   # 7 段大数字时钟（夜间超大时钟 + 离线兜底共用）
│   ├── src/TimeStore.cpp/.h      # NVS 时间持久化 + POSIX 时区同步
│   ├── src/CrashGuard.h          # 防卡死：连续崩溃自动回退 native-mario
│   ├── lib/
│   │   ├── cw-commons/           # ★ 核心服务（改动最多）
│   │   │   ├── CWWebServer.h/.cpp    HTTP 服务 + SPIFFS 主题上传/删除/列表 + 热切换
│   │   │   ├── SettingsWebPage.h     ★ 整个中文设置页（内联 CSS，gzip 预压缩）
│   │   │   ├── CWPreferences.h       NVS 参数（含夜间策略、autoRotate）
│   │   │   ├── CWDateTime.h/.cpp     ezTime 时间封装（NTP 多服务器重试 + POSIX 同步）
│   │   │   ├── DisplayControlLogic.h 纯 C++ 自动亮度与夜间策略状态机（可原生单测）
│   │   │   └── WiFiController.h      非阻塞配网
│   │   ├── cw-gfx-engine/        # 图形引擎（Locator / EventBus / Sprite）
│   │   ├── native-mario/         # 原生 Mario 时钟
│   │   ├── native-pacman/        # 原生吃豆人时钟
│   │   └── canvas/               # ★ Canvas 引擎（JSON 解释器 + PNG 解码，唯一源码）
│   ├── custom-themes/adaptive/   # 备选三档光照主题（当前未编译进固件）
│   └── clockfaces/               # 上游官方主题 submodule（未修改）
├── canvas/
│   ├── themes/                   # 主题 JSON 描述文件（纯 JSON）
│   └── previews/                 # 主题预览图与动画对照图（PNG/GIF）
├── editor/
│   ├── canvas_designer.py        # 桌面主题设计器 GUI
│   └── tools/                    # 主题生成与字体提取脚本
├── dist/                         # 烧录产物 + flash.ps1 + firmware.bin
├── tools/                        # 辅助脚本（gzip_page.py、png_to_rgb565.py 等）
├── hardware/WIRING.md            # 引脚表、LDR 电路、排障
└── docs/                         # 架构文档、使用说明、HANDOFF*、presentations/ 演示文稿
```

> **说明**：Canvas 引擎已统一归并到 `firmware/lib/canvas/`（与 `native-mario`/`native-pacman` 同级），不再使用 symlink/junction 双目录副本。

---

## 4. 引擎架构

**三种引擎**（运行时由 NVS 的 `clockfaceEngine` 选择，切换**无需重启**）：

| 引擎标识 | 说明 |
|---|---|
| `canvas` | Canvas 引擎，运行时解析 JSON 主题（存设备 SPIFFS 本地加载），可上传任意主题 |
| `native-mario` | 原生 Mario，图片编译进 flash，零 RAM 开销 |
| `native-pacman` | 原生吃豆人，同上 |

- 注册点：`firmware/src/ClockfaceManager.cpp` 的 `instantiate()` + `catalog()`
- `IClockface` 接口：`setup(CWDateTime*)` + `update()`
- 引擎切换、canvas 主题切换、自动换盘、`/rotate` **全部已改成热切换（不重启）**，通过 `pendingEngine` / `pendingCanvasReload` / `pendingRebuild` 三个标志在 `loop()` 里延迟重建

> 历史背景：上游主题是「编译期注入一个 `Clockface` 类」的方式，一次只能编一个。本项目已改成「多个引擎类同时编进固件（`MarioClockface` / `PacmanClockface` / `CanvasClockface`），运行时按 NVS 选择」。

---

## 5. 已实现的功能（相对上游的定制）

### 5.1 中文设置页
- 完全自包含（CSS 内联，零外网 CDN 依赖），gzip 预压缩（`tools/gzip_page.py`）
- 分组：显示 / 时间 / 硬件 / Canvas 主题 / 主题引擎

### 5.2 Canvas 主题引擎（本地优先）
- 主题 JSON 存设备 **SPIFFS**，启动时本地加载，**不依赖网络**
- 支持上传 / 删除 / 列表 / 预览 / 手动切换 / 自动换盘（每天 00:00 按字母序循环）
- JSON 缓冲 **16KB**（`DynamicJsonDocument doc(16384)`）—— 注意：曾经试过 48KB，但 48KB(JSON)+48KB(PNG) 会把堆切碎、lwIP 拿不到连续缓冲，已回退到 16KB 保网络稳定

### 5.3 夜间策略（省电模式，按环境亮度）
- `nightMode`：0=关闭 / 1=关 LED（全黑）/ 2=超大时钟（7 段大数字）
- 触发条件：`analogRead(ldrPin) < nightLdr`（亮度阈值，默认 200）
- 双重防抖：迟滞 120 + 状态需持续 5 秒（避免 LDR 读数抖动导致屏幕闪烁）
- 退出夜间时自动重建 clockface，恢复原主题画面

### 5.4 其他
- **OTA 空中升级**（双分区，设置页上传 `dist/firmware.bin`）
- **自动亮度**（LDR + 10 档映射 + 迟滞）
- **离线兜底**（WiFi 连不上时画 7 段大数字 + `no wifi` 提示）
- **CrashGuard 防卡死**（连续崩溃 ≥3 次自动回退 native-mario）

---

## 6. 工具链 & 常用命令

```powershell
# 编译（在 Windows 上，pio 在 venv 里）
~/.platformio/penv/Scripts/pio.exe run -d firmware/ -e esp32dev

# 烧录（按住 BOOT 键不放！见第 7 节）
cd dist
.\flash.ps1                # 自动枚举串口
.\flash.ps1 -Port COM6     # 指定串口

# 改完设置页后必须重生成 gzip（否则浏览器看到的还是旧页面）
python tools/gzip_page.py

# 主题上传（命令行）
curl -X POST --data-binary "@canvas/themes/pac-man.json" \
  -H "Content-Type: application/json" \
  "http://<设备IP>/theme?name=pac-man"

# 查看配置
curl -D - -o /dev/null http://<设备IP>/get | grep ^X-
```

**HTTP 接口**：

| 路由 | 方法 | 说明 |
|---|---|---|
| `/` | GET | 中文设置页 |
| `/get` | GET | 204 + 全部配置在 `X-<key>` 响应头 |
| `/set?k=v` | POST | 写单个参数 |
| `/themes` | GET | 列出本地主题（每行一个） |
| `/theme?name=x` | POST | 上传主题 JSON |
| `/theme-delete?name=x` | POST | 删除主题 |
| `/rotate` | POST | 切到下一个主题（热切换） |
| `/restart` | POST | 重启 |
| `/update` | POST | OTA 固件升级 |

---

## 7. 关键结论 & 踩坑速查（**给 Gemini，别重复踩**）

### 7.1 烧录必须手动按住 BOOT
这块板 **DTR 未接 IO0**，esptool 自动复位进不了下载模式，必然报 `Wrong boot mode (0x13)`。
**唯一方法**：手动按住 BOOT 不放 + 默认复位（别加 `--no-reset`）。
成功标志：串口出现 `boot:0x3 (DOWNLOAD_BOOT)`。

### 7.2 OTA 双分区
app0 @0x10000，app1 @0x1E0000。串口直烧 0x10000 只改 app0，设备若从 app1 启动则不生效。用 OTA（`/update`）会自动写空闲分区并切换。OTA 推送时设备会重启、不返回 HTTP 响应，客户端挂起直到超时是正常现象。

### 7.3 时间源：以 `ezt::now()` 为准，同步 libc `TZ` 与 `settimeofday`
**ezTime 的 `setTime()` 只更新内部 `_last_sync_time`，不调用 `settimeofday`，所以未同步时系统 `time(nullptr)` 恒为 1970。**
`CWDateTime::begin()` 在 NTP 同步成功后会同步写入 `settimeofday` 与 `TZ`，`TimeStore` 与 `OfflineClock` 均优先读 `ezt::now()` 并在离线时回退 `time(nullptr)`。

### 7.4 NVS key 名不能超过 15 字符
ESP32 NVS 的 key 上限 15 字节，超了 `putXxx` 会**静默失败**（值写不进去，读回恒为默认值）。
踩坑记录：`nightLdrThreshold`（17 字符）写不进去，已改名 `nightLdr`（8 字符）。

### 7.5 闪屏根因（写新主题必读）
单缓冲 DMA 面板，`update()` 每轮全屏重画必闪。正确做法：静态内容 setup 画一次，动态部分「擦旧位置→画新位置」局部更新，擦除要从背景快照恢复原色。

### 7.6 Canvas 主题的限制
- JSON 缓冲 **16KB**，超了溢出（大主题如 mario 34KB 放不进去，要靠压缩图片解决，不能靠加大缓冲——加大缓冲会把堆切碎导致 lwIP 无连续缓冲）
- 单张图片 base64 解码后 ≤4096 字节（`IMAGE_BUFFER_SIZE 4096`）、宽 ≤64px、必须 PNG
- Canvas 无逻辑能力（不支持 if/循环/计算），复杂动效要写 C++ 原生主题
- **PNG 位深**：只有 1/2 位深索引色会让 PNGdec 崩，4/8 位安全，8 位调色板省 20~30% 体积

### 7.7 亮度上限
`DISPLAY_BRIGHT_MAX = 180`，5V 电源在 200 附近就掉电重启（Brownout，不是软件 bug）。

### 7.8 已修过的重要 bug（别回退）
- **HTTP 死循环**：`handleHttpRequest()` 读循环必须有 2 秒超时（`requestDeadline`），否则「连上但不发请求」的客户端会卡死整个 loop
- **设置页 gzip**：页面以 gzip 发给浏览器，改完 `SettingsWebPage.h` 必须重跑 `tools/gzip_page.py`
- **热切换 bug**：`applySetting` 里不能提前改 `clockfaceEngine`（会让主循环「目标==当前」判断失效、热切换永不触发），要由 `switchClockfaceEngine` 统一更新
- **Canvas 位移 bug**：`handleSpriteMovement` 要解耦到每轮主循环，`(currentSecond*1000)%moveStartTime==0` 取模 bug 已删
- 更完整的 bug 清单见 `docs/HANDOFF.md` 第 6 节

---

## 8. 当前状态 & 仓库约定

- 版本 `1.6.7`，已提交到 `main`（commit `7aee7ef`）
- 引擎：canvas / native-mario / native-pacman（**大冬会 native-wintergames 已删除**，canvasServer 远程下载已删除，主题统一本地 SPIFFS 加载）
- `components/arduino` 是**独立子模块**，提交时它的改动要排除
- 敏感信息（WiFi 密码/SSID）绝不入库，`.gitignore` 已排除 `*_wifi_*.xml`
- remote = `https://github.com/qtfyzzl/clockwise.git`，用户个人仓库，直接推 `main`（不走 PR）

---

## 9. 接手后建议先做

1. 读 `docs/HANDOFF.md`（更详细的内部交接，含完整 bug 清单和踩坑速查）
2. 读 `docs/使用说明.md`（面向用户的完整操作说明）
3. 读 `docs/NATIVE-VS-CANVAS.md`（两种引擎的对比和取舍）
4. `cd C:\Users\26541\WorkBuddy\clockwise`，确认 `firmware/lib/` 下各引擎目录（`canvas` / `native-mario` / `native-pacman`）状态正常
5. 设备 IP 会变，从串口日志或路由器后台查
6. 改任何 64×64 布局前，先跑 `tools/preview_clockface.py` 出图核对（已抓出过两次几何错误）
