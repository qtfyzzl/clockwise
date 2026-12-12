#include "unity.h"

void setUp(void) {
  // set stuff up here
}

void tearDown(void) {
  // clean stuff up here
}

void test_function_should_be_true(void) {
  TEST_ASSERT_TRUE(true);
}

// Defined in WiFiSetupStateMachineTests.cpp & DisplayControlLogicTests.cpp
void run_wifi_setup_state_machine_tests(void);
void run_display_control_logic_tests(void);

int runUnityTests(void) {
  UNITY_BEGIN();
  RUN_TEST(test_function_should_be_true);
  run_wifi_setup_state_machine_tests();
  run_display_control_logic_tests();
  return UNITY_END();
}


int main() {
  runUnityTests();  
}

