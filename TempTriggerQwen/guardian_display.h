#ifndef GUARDIAN_DISPLAY_H
#define GUARDIAN_DISPLAY_H

#include <stddef.h>

void guardian_display_init();
void guardian_display_show_readings(const float *temperatures_c, size_t count,
                                    float guardian_max_c, float alarm_threshold_c);

#endif  // GUARDIAN_DISPLAY_H
