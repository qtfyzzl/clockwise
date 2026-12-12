#pragma once

#include <stdint.h>

namespace cw
{

  inline bool isValidI2SSpeed(uint32_t speed)
  {
    return speed == 8000000UL || speed == 16000000UL || speed == 20000000UL;
  }

  inline bool isValidDriver(uint32_t drv)
  {
    return drv <= 5;
  }

  /**
   * 整数线性映射（与 Arduino map() 一致，额外防止 inMin == inMax 除零）。
   */
  inline int32_t mapRange(int32_t x, int32_t inMin, int32_t inMax, int32_t outMin, int32_t outMax)
  {
    if (inMax == inMin)
      return outMin;
    return (x - inMin) * (outMax - outMin) / (inMax - inMin) + outMin;
  }

  /**
   * 自动亮度控制器（纯 C++，无 Arduino 依赖，可原生单测）。
   *
   * 规则：
   *   1. ldrMax <= ldrMin 时阈值无效，直接输出用户设定的 maxBright。
   *   2. 输入钳位到 [ldrMin, ldrMax]，避免 Arduino map() 下溢回绕。
   *   3. 映射到 1..10 档，跨 2 档以上（或首次初始化 / 需关屏）才更新亮度，防止灯光微抖闪屏。
   */
  class AutoBrightnessController
  {
  public:
    static const uint8_t MIN_BRIGHT_DISPLAY_ON = 4;
    static const uint8_t MIN_BRIGHT_DISPLAY_OFF = 0;
    static const uint8_t SLOT_MAX = 10;

    void invalidate()
    {
      initialized_ = false;
    }

    /**
     * 评估当前光照读数。返回 true 表示亮度发生变化，应将 outBright 写入面板。
     */
    bool evaluate(int16_t raw, uint16_t ldrMin, uint16_t ldrMax, uint8_t maxBright, uint8_t &outBright)
    {
      if (ldrMax <= ldrMin)
      {
        if (!initialized_ || currentSlot_ != SLOT_MAX || lastBright_ != maxBright)
        {
          initialized_ = true;
          currentSlot_ = SLOT_MAX;
          lastBright_ = maxBright;
          outBright = maxBright;
          return true;
        }
        return false;
      }

      int32_t clamped = raw;
      if (clamped < (int32_t)ldrMin) clamped = (int32_t)ldrMin;
      if (clamped > (int32_t)ldrMax) clamped = (int32_t)ldrMax;

      const uint8_t onFloor = (maxBright < MIN_BRIGHT_DISPLAY_ON) ? maxBright : MIN_BRIGHT_DISPLAY_ON;
      const uint8_t minBright = (raw < (int16_t)ldrMin) ? MIN_BRIGHT_DISPLAY_OFF : onFloor;

      const uint8_t slot = (uint8_t)mapRange(clamped, (int32_t)ldrMin, (int32_t)ldrMax, 1, SLOT_MAX);
      const uint8_t bright = (uint8_t)mapRange(slot, 1, SLOT_MAX, minBright, maxBright);

      const int slotDiff = (int)currentSlot_ - (int)slot;
      const int absDiff = slotDiff < 0 ? -slotDiff : slotDiff;

      if (!initialized_ || absDiff >= 2 || (bright == 0 && lastBright_ != 0))
      {
        initialized_ = true;
        currentSlot_ = slot;
        lastBright_ = bright;
        outBright = bright;
        return true;
      }
      return false;
    }

    uint8_t currentSlot() const { return currentSlot_; }
    uint8_t lastBright() const { return lastBright_; }

  private:
    bool initialized_ = false;
    uint8_t currentSlot_ = 255;
    uint8_t lastBright_ = 0;
  };

  enum class NightAction : uint8_t
  {
    None,
    EnterNight,
    ExitNight,
  };

  /**
   * 夜间策略状态机（纯 C++，无 Arduino 依赖，可原生单测）。
   *
   * 双重防抖避免 LDR 噪声造成屏幕闪烁：
   *   1. 迟滞：进入需 raw < threshold，退出需 raw >= min(threshold + hysteresis, adcMax)。
   *   2. 时间：候选状态需持续 settleMs 才真正切换（millis() 回绕安全）。
   */
  class NightStrategyStateMachine
  {
  public:
    struct Config
    {
      int16_t hysteresis = 120;
      uint32_t settleMs = 5000;
      int16_t adcMax = 4095;
    };

    NightStrategyStateMachine() {}
    explicit NightStrategyStateMachine(const Config &config) : config_(config) {}

    NightAction update(uint8_t nightMode, int16_t raw, uint16_t threshold, uint32_t nowMs)
    {
      if (nightMode == 0)
      {
        lastCandidate_ = false;
        candidateSinceMs_ = nowMs;
        if (inNight_)
        {
          inNight_ = false;
          return NightAction::ExitNight;
        }
        return NightAction::None;
      }

      int32_t exitThreshold = (int32_t)threshold + config_.hysteresis;
      if (exitThreshold > config_.adcMax)
        exitThreshold = config_.adcMax;

      const bool candidate = inNight_ ? (raw < exitThreshold) : (raw < (int32_t)threshold);

      if (candidate != lastCandidate_)
      {
        lastCandidate_ = candidate;
        candidateSinceMs_ = nowMs;
      }

      if (candidate != inNight_ && (uint32_t)(nowMs - candidateSinceMs_) >= config_.settleMs)
      {
        inNight_ = candidate;
        return inNight_ ? NightAction::EnterNight : NightAction::ExitNight;
      }

      return NightAction::None;
    }

    bool inNight() const { return inNight_; }

  private:
    Config config_;
    bool inNight_ = false;
    bool lastCandidate_ = false;
    uint32_t candidateSinceMs_ = 0;
  };

} // namespace cw
