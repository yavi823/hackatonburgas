#ifndef DEVICE_CLOCK_H
#define DEVICE_CLOCK_H

#include <stddef.h>

// UTC is supplied by the ESP32 system clock after NTP synchronization.
// Returns false until the system clock has a plausible synchronized epoch.
bool device_clock_format_utc(char *out, size_t capacity);

#endif  // DEVICE_CLOCK_H
