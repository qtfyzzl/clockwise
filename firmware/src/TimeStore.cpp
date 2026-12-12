#include "TimeStore.h"

#include <Arduino.h>
#include <time.h>
#include <sys/time.h>
#include <stdlib.h>
#include <ezTime.h>

#include <CWPreferences.h>

namespace
{
  // 2023-11-14 之后的时间才算"有效"，用来区分"真的同步过"和"开机默认值 1970"
  const time_t MIN_VALID_EPOCH = 1700000000L;
  const uint32_t MIN_VALID_EPOCH_U32 = 1700000000UL;

  const unsigned long SAVE_INTERVAL_MS = 30UL * 60UL * 1000UL;   // 30 分钟

  unsigned long lastSaveMillis = 0;
  bool savedOnce = false;
}

namespace time_store
{
  void applyTimeZone()
  {
    ClockwiseParams *p = ClockwiseParams::getInstance();
    // 优先使用用户手动填的 POSIX 串，其次回退到上次在线解析并缓存的 POSIX 串
    const String &posix = (p->manualPosix.length() > 0) ? p->manualPosix : p->cachedPosix;
    if (posix.length() == 0)
      return;

    const char *sysTz = (posix == "UTC") ? "UTC0" : posix.c_str();
    setenv("TZ", sysTz, 1);
    tzset();
  }

  void restore()
  {
    applyTimeZone();

    const uint32_t saved = ClockwiseParams::getInstance()->lastEpoch;
    if (saved < MIN_VALID_EPOCH_U32)
      return;                                  // 从来没有同步成功过
    if (time(nullptr) >= MIN_VALID_EPOCH)
      return;                                  // 系统时间已经是对的，别覆盖

    struct timeval tv;
    tv.tv_sec = (time_t)saved;
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);

    Serial.printf("[Time] 无网络，用存档时间恢复: %lu\n", (unsigned long)saved);
  }

  void saveIfDue()
  {
    // 优先取 ezTime 的软件时间（NTP 同步直接更新它），离线未同步时回退系统时间
    const time_t ezNow = ezt::now();
    const time_t now = (ezNow >= MIN_VALID_EPOCH) ? ezNow : time(nullptr);
    if (now < MIN_VALID_EPOCH)
      return;                                  // 时间还不可信，存了反而污染存档

    if (savedOnce && (millis() - lastSaveMillis) < SAVE_INTERVAL_MS)
      return;

    lastSaveMillis = millis();
    savedOnce = true;

    ClockwiseParams *p = ClockwiseParams::getInstance();
    p->lastEpoch = (uint32_t)now;
    p->saveLastEpoch();   // 只写这一个键，别为存时间把整张参数表重写一遍
  }
}
