#ifndef DEVICE_CLOCK_H
#define DEVICE_CLOCK_H

#include <stddef.h>

// NTP synchronizes the ESP32 system clock; the configured timezone formats Bulgarian local time.
// Returns false until the system clock has a plausible synchronized epoch.
bool device_clock_format_local(char *out, size_t capacity);

#endif  // DEVICE_CLOCK_H
