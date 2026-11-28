#include "device_clock.h"

#include <time.h>

bool device_clock_format_utc(char *out, size_t capacity) {
  if (!out || capacity < 21) return false;
  out[0] = '\0';
  const time_t now = time(nullptr);
  // Reject the default epoch and obviously unsynchronized clocks.
  if (now < 1700000000) return false;
  struct tm utc = {};
  if (gmtime_r(&now, &utc) == nullptr) return false;
  return strftime(out, capacity, "%Y-%m-%dT%H:%M:%SZ", &utc) == 20;
}
