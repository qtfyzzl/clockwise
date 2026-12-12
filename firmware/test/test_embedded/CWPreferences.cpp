#define CW_PREF_DB_NAME "clockwise_test"

#include "unity.h"
#include "Arduino.h"
#include "CWPreferences.h"
#include <Update.h>
#include <WebServer.h>
#include <DNSServer.h>


void setUp(void) {
}

void tearDown(void) {
  // clean stuff up here
}

void test_function_should_get_default_values(void) {
  ClockwiseParams::getInstance()->load();
  TEST_ASSERT_EQUAL_STRING("Asia/Shanghai", ClockwiseParams::getInstance()->timeZone.c_str());
  TEST_ASSERT_EQUAL_STRING("time.google.com", ClockwiseParams::getInstance()->ntpServer.c_str());
  TEST_ASSERT_EQUAL(32, ClockwiseParams::getInstance()->displayBright);
  TEST_ASSERT_EQUAL(true, ClockwiseParams::getInstance()->use24hFormat);
  TEST_ASSERT_EQUAL_STRING("canvas", ClockwiseParams::getInstance()->clockfaceEngine.c_str());
  TEST_ASSERT_EQUAL(0, ClockwiseParams::getInstance()->nightMode);
  TEST_ASSERT_EQUAL(200, ClockwiseParams::getInstance()->nightLdrThreshold);
}

int runUnityTests(void) {
  UNITY_BEGIN();
  RUN_TEST(test_function_should_get_default_values);
  return UNITY_END();
}

void setup() 
{  
  delay(2000);
  runUnityTests();  
}
void loop() {}

