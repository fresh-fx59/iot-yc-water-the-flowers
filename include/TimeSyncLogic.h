#ifndef TIME_SYNC_LOGIC_H
#define TIME_SYNC_LOGIC_H

#include <time.h>

// ============================================
// Pure NTP sync logic (native testable)
//
// The system epoch is Moscow LOCAL time (no TZ is ever set), the same value
// the DS3231 holds. NTP gives UTC, so the offset is added exactly once, here.
// ============================================

namespace TimeSyncLogic {

// An NTP answer below this is not real time (before 2026-01-01).
const unsigned long MIN_VALID_NTP_UTC = 1767225600UL;

inline unsigned long localEpochToUtc(unsigned long localEpoch, long offsetSec) {
  return localEpoch - offsetSec;
}

// Io must provide:
//   void startNtp();             forget any old answer, then send a request
//   unsigned long ntpUtc();      UTC seconds of the answer, 0 = none yet
//   void stopNtp();
//   void waitMs(unsigned long);
//   void setClock(time_t local); write the DS3231 and the system time
// setClock() is called only with a time that came from an NTP answer. The
// current system time is never read, so a stale clock cannot look like success.
template <typename Io>
bool syncFromNtp(Io &io, long offsetSec, unsigned long timeoutMs,
                 unsigned long pollMs, time_t &localOut) {
  io.startNtp();
  unsigned long utc = io.ntpUtc();
  for (unsigned long waited = 0;
       utc < MIN_VALID_NTP_UTC && waited < timeoutMs; waited += pollMs) {
    io.waitMs(pollMs);
    utc = io.ntpUtc();
  }
  io.stopNtp();

  if (utc < MIN_VALID_NTP_UTC) {
    return false;
  }

  localOut = static_cast<time_t>(utc) + offsetSec;
  io.setClock(localOut);
  return true;
}

}  // namespace TimeSyncLogic

#endif  // TIME_SYNC_LOGIC_H
