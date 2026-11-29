#include "temp_sensor.h"

#include <Arduino.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <math.h>

#define TEMP_SENSOR_MAX_DEVICES 8

static OneWire *g_one_wire = nullptr;
static DallasTemperature *g_sensors = nullptr;
static DeviceAddress g_addresses[TEMP_SENSOR_MAX_DEVICES];
static size_t g_discovered_count = 0;
static size_t g_expected_count = 0;

static void print_address(const DeviceAddress addr) {
  for (uint8_t i = 0; i < 8; ++i) {
    if (addr[i] < 16) {
      Serial.print('0');
    }
    Serial.print(addr[i], HEX);
  }
}

static void discover_sensors() {
  if (g_sensors == nullptr) {
    return;
  }

  g_sensors->begin();
  const uint8_t bus_count = g_sensors->getDeviceCount();
  const size_t cap = (g_expected_count < TEMP_SENSOR_MAX_DEVICES)
                         ? g_expected_count
                         : TEMP_SENSOR_MAX_DEVICES;

  g_discovered_count = 0;
  for (uint8_t i = 0; i < bus_count && g_discovered_count < cap; ++i) {
    if (g_sensors->getAddress(g_addresses[g_discovered_count], i)) {
      g_sensors->setResolution(g_addresses[g_discovered_count], 12);
      Serial.printf("  Sensor %u ROM: ", (unsigned)(g_discovered_count + 1));
      print_address(g_addresses[g_discovered_count]);
      Serial.println();
      g_discovered_count++;
    }
  }
}

void temp_sensor_init(uint8_t pin, size_t expected_count) {
  if (g_sensors != nullptr) {
    return;
  }

  g_expected_count = (expected_count > TEMP_SENSOR_MAX_DEVICES)
                         ? TEMP_SENSOR_MAX_DEVICES
                         : expected_count;
  g_one_wire = new OneWire(pin);
  g_sensors = new DallasTemperature(g_one_wire);

  Serial.printf("Initializing 1-Wire DS18B20 bus on GPIO %u...\n", pin);
  discover_sensors();
  Serial.printf("DS18B20 sensors discovered: %u / %u\n",
                (unsigned)g_discovered_count, (unsigned)g_expected_count);
}

bool temp_sensor_read_all_c(float *temps_c_out, size_t count) {
  return temp_sensor_read_available_c(temps_c_out, count) == count;
}

size_t temp_sensor_read_available_c(float *temps_c_out, size_t count) {
  if (g_sensors == nullptr || temps_c_out == nullptr ||
      count == 0 || count > TEMP_SENSOR_MAX_DEVICES) {
    return 0;
  }

  for (size_t i = 0; i < count; ++i) {
    temps_c_out[i] = NAN;
  }
  if (g_discovered_count == 0 || g_discovered_count < count) {
    discover_sensors();
  }
  if (g_discovered_count == 0) return 0;

  g_sensors->requestTemperatures();
  size_t valid_count = 0;
  const size_t readable_count = (g_discovered_count < count) ? g_discovered_count : count;
  for (size_t i = 0; i < readable_count; ++i) {
    const float temp_c = g_sensors->getTempC(g_addresses[i]);
    if (temp_c == DEVICE_DISCONNECTED_C || isnan(temp_c)) {
      continue;
    }
    temps_c_out[i] = temp_c;
    ++valid_count;
  }
  if (valid_count < readable_count) {
    g_discovered_count = 0;  // Force ROM re-discovery on next poll.
  }
  return valid_count;
}

size_t temp_sensor_discovered_count(void) {
  return g_discovered_count;
}
