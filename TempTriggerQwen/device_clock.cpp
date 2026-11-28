#include "device_clock.h"

#include <time.h>

bool device_clock_format_local(char *out, size_t capacity) {
  if (!out || capacity < 25) return false;
  out[0] = '\0';
  const time_t now = time(nullptr);
  // Reject the default epoch and obviously unsynchronized clocks.
  if (now < 1700000000) return false;
  struct tm local = {};
  if (localtime_r(&now, &local) == nullptr) return false;
  // Include the numeric local offset (+0200 in EET, +0300 in EEST).
  return strftime(out, capacity, "%Y-%m-%dT%H:%M:%S%z", &local) == 24;
}
