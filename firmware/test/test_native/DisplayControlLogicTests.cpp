#include "unity.h"
#include <stdint.h>

// Included by relative path so the native env does not pull Arduino dependencies.
#include "../../lib/cw-commons/DisplayControlLogic.h"

using cw::AutoBrightnessController;
using cw::NightAction;
using cw::NightStrategyStateMachine;

void test_hardware_validators(void)
{
  TEST_ASSERT_TRUE(cw::isValidI2SSpeed(8000000UL));
  TEST_ASSERT_TRUE(cw::isValidI2SSpeed(16000000UL));
  TEST_ASSERT_TRUE(cw::isValidI2SSpeed(20000000UL));
  TEST_ASSERT_FALSE(cw::isValidI2SSpeed(0));
  TEST_ASSERT_FALSE(cw::isValidI2SSpeed(10000000UL));

  for (uint32_t d = 0; d <= 5; d++)
    TEST_ASSERT_TRUE(cw::isValidDriver(d));
  TEST_ASSERT_FALSE(cw::isValidDriver(6));
}

void test_auto_brightness_invalid_thresholds_use_max(void)
{
  AutoBrightnessController ctrl;
  uint8_t bright = 0;

  TEST_ASSERT_TRUE(ctrl.evaluate(500, 300, 300, 120, bright));
  TEST_ASSERT_EQUAL_UINT8(120, bright);
  // Same config without changes does not re-emit
  TEST_ASSERT_FALSE(ctrl.evaluate(900, 300, 300, 120, bright));

  // If maxBright changes, it updates
  TEST_ASSERT_TRUE(ctrl.evaluate(900, 300, 0, 80, bright));
  TEST_ASSERT_EQUAL_UINT8(80, bright);
}

void test_auto_brightness_clamping_monotonic_and_hysteresis(void)
{
  AutoBrightnessController ctrl;
  uint8_t bright = 0;

  // Below ldrMin -> screen turns off (0)
  TEST_ASSERT_TRUE(ctrl.evaluate(50, 200, 1000, 180, bright));
  TEST_ASSERT_EQUAL_UINT8(0, bright);
  TEST_ASSERT_EQUAL_UINT8(1, ctrl.currentSlot());

  // Repeated below-min stays quiet (no 3s spam)
  TEST_ASSERT_FALSE(ctrl.evaluate(40, 200, 1000, 180, bright));

  // Slot 2 (delta = 1 < 2) is absorbed by hysteresis
  TEST_ASSERT_FALSE(ctrl.evaluate(290, 200, 1000, 180, bright));

  // Slot 3 (delta >= 2) updates brightness
  TEST_ASSERT_TRUE(ctrl.evaluate(380, 200, 1000, 180, bright));
  TEST_ASSERT_TRUE(bright >= 4 && bright < 180);

  // Far above ldrMax clamps to maxBright instead of overflowing uint8_t
  TEST_ASSERT_TRUE(ctrl.evaluate(4095, 200, 1000, 180, bright));
  TEST_ASSERT_EQUAL_UINT8(180, bright);
  TEST_ASSERT_EQUAL_UINT8(10, ctrl.currentSlot());
}

void test_auto_brightness_respects_low_max_bright_and_invalidate(void)
{
  AutoBrightnessController ctrl;
  uint8_t bright = 0;

  // If maxBright < MIN_BRIGHT_DISPLAY_ON (4), floor must not exceed maxBright
  TEST_ASSERT_TRUE(ctrl.evaluate(250, 200, 1000, 2, bright));
  TEST_ASSERT_EQUAL_UINT8(2, bright);

  // invalidate() forces next evaluate to emit even on identical reading
  ctrl.invalidate();
  TEST_ASSERT_TRUE(ctrl.evaluate(250, 200, 1000, 2, bright));
  TEST_ASSERT_EQUAL_UINT8(2, bright);
}

void test_night_strategy_debounce_and_hysteresis(void)
{
  NightStrategyStateMachine::Config cfg;
  cfg.hysteresis = 120;
  cfg.settleMs = 5000;
  cfg.adcMax = 4095;
  NightStrategyStateMachine fsm(cfg);

  // Start bright -> stay day
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 800, 200, 1000));
  TEST_ASSERT_FALSE(fsm.inNight());

  // Transient dark spike (< 5s) does not trigger night
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 100, 200, 2000));
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 100, 200, 6999));
  TEST_ASSERT_FALSE(fsm.inNight());
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 250, 200, 7000)); // brief recovery resets timer

  // Sustained dark for 5000ms enters night
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 150, 200, 10000));
  TEST_ASSERT_EQUAL(NightAction::EnterNight, fsm.update(2, 150, 200, 15000));
  TEST_ASSERT_TRUE(fsm.inNight());

  // Hysteresis band [200, 319]: remains in night even after 5s
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 280, 200, 16000));
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 319, 200, 25000));
  TEST_ASSERT_TRUE(fsm.inNight());

  // Above exit threshold (320) for 5s exits night
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 320, 200, 26000));
  TEST_ASSERT_EQUAL(NightAction::ExitNight, fsm.update(2, 320, 200, 31000));
  TEST_ASSERT_FALSE(fsm.inNight());
}

void test_night_strategy_high_threshold_clamp_and_disable_while_active(void)
{
  NightStrategyStateMachine fsm;

  // Threshold 4050 + 120 would be 4170 without clamping to 4095;
  // clamping allows raw == 4095 to exit night.
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(1, 3000, 4050, 0));
  TEST_ASSERT_EQUAL(NightAction::EnterNight, fsm.update(1, 3000, 4050, 5000));
  TEST_ASSERT_TRUE(fsm.inNight());

  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(1, 4095, 4050, 6000));
  TEST_ASSERT_EQUAL(NightAction::ExitNight, fsm.update(1, 4095, 4050, 11000));
  TEST_ASSERT_FALSE(fsm.inNight());

  // Disabling nightMode (0) while inNight must immediately emit ExitNight
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 50, 200, 20000));
  TEST_ASSERT_EQUAL(NightAction::EnterNight, fsm.update(2, 50, 200, 25000));
  TEST_ASSERT_TRUE(fsm.inNight());
  TEST_ASSERT_EQUAL(NightAction::ExitNight, fsm.update(0, 50, 200, 26000));
  TEST_ASSERT_FALSE(fsm.inNight());
}

void test_night_strategy_survives_millis_wraparound(void)
{
  NightStrategyStateMachine fsm;
  const uint32_t start = 0xFFFFF000u; // 4096ms before wrap

  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 100, 200, start));
  TEST_ASSERT_EQUAL(NightAction::None, fsm.update(2, 100, 200, start + 4999u));
  TEST_ASSERT_EQUAL(NightAction::EnterNight, fsm.update(2, 100, 200, start + 5000u));
  TEST_ASSERT_TRUE(fsm.inNight());
}

void run_display_control_logic_tests(void)
{
  RUN_TEST(test_hardware_validators);
  RUN_TEST(test_auto_brightness_invalid_thresholds_use_max);
  RUN_TEST(test_auto_brightness_clamping_monotonic_and_hysteresis);
  RUN_TEST(test_auto_brightness_respects_low_max_bright_and_invalidate);
  RUN_TEST(test_night_strategy_debounce_and_hysteresis);
  RUN_TEST(test_night_strategy_high_threshold_clamp_and_disable_while_active);
  RUN_TEST(test_night_strategy_survives_millis_wraparound);
}
