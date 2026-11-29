#ifndef TEMP_SENSOR_H
#define TEMP_SENSOR_H

#include <stddef.h>
#include <stdint.h>

/* Initializes the DS18B20 1-Wire bus on pin and discovers up to expected_count sensors. */
void temp_sensor_init(uint8_t pin, size_t expected_count);

/* Requests a simultaneous conversion and reads count temperatures in Celsius. */
bool temp_sensor_read_all_c(float *temps_c_out, size_t count);

/* Reads each currently discovered sensor into its matching slot; missing slots become NAN. */
size_t temp_sensor_read_available_c(float *temps_c_out, size_t count);

/* Returns the number of DS18B20 ROM addresses currently discovered on the bus. */
size_t temp_sensor_discovered_count(void);

#endif  // TEMP_SENSOR_H
