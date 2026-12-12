#pragma once

#include <Arduino.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include <CWDateTime.h>
#include <IClockface.h>

// 表盘引擎标识（存入 NVS 的 clockfaceEngine）
extern const char *ENGINE_NATIVE_MARIO;
extern const char *ENGINE_NATIVE_PACMAN;
extern const char *ENGINE_CANVAS;

/**
 * 统一管理表盘引擎的注册清单、创建、异常降级与热切换。
 *
 * 历史上所有引擎实例化与 pending* 标志消费全写在 main.cpp 里；
 * 抽成独立模块后，main.cpp 只保留系统生命周期与硬件/网络调度。
 */
class ClockfaceManager
{
public:
  ~ClockfaceManager();

  static const char *engineClockfaceId(const String &engine);
  static const char *catalog();

  // 启动阶段先创建对象（在 WiFi 之前让 Canvas 构造函数预抢 48KB PNG 缓冲）
  void createInitial(const String &engine, MatrixPanel_I2S_DMA *display);

  // 网络就绪后执行首次 setup（失败自动降级到 native-mario）
  void setupInitial(MatrixPanel_I2S_DMA *display, CWDateTime *dt);

  // 热切换表盘引擎（delete 旧实例 → 清屏 → 创建新实例 → setup，不重启）
  void switchEngine(const String &engine, MatrixPanel_I2S_DMA *display, CWDateTime *dt);

  // 消费 CWWebServer 上的 pendingRebuild / pendingCanvasReload / pendingEngine
  void processPending(MatrixPanel_I2S_DMA *display, CWDateTime *dt);

  void update();

private:
  IClockface *clockface_ = nullptr;

  static IClockface *instantiate(const String &engine, Adafruit_GFX *display);
  static bool setupSafely(IClockface *cf, CWDateTime *dt);
};
