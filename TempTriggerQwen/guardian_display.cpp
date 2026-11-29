#include "guardian_display.h"

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <Wire.h>
#include <math.h>

#include "guardian_display_config.h"

static Adafruit_SSD1306 g_display(GUARDIAN_DISPLAY_WIDTH, GUARDIAN_DISPLAY_HEIGHT, &Wire, -1);
static bool g_display_ready = false;
static uint8_t g_display_address = GUARDIAN_DISPLAY_I2C_ADDRESS;

static bool i2c_device_present(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

void guardian_display_init() {
  Wire.begin(GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
  Wire.setClock(100000);
  delay(20);
  Serial.printf("[OLED] Scanning I2C (SDA GPIO%u, SCL GPIO%u)...\n",
                GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
  int found = 0;
  bool supported_display_found = false;
  for (uint8_t address = 1; address < 127; ++address) {
    if (!i2c_device_present(address)) continue;
    ++found;
    Serial.printf("[OLED] I2C device found at 0x%02X.\n", address);
    if (!supported_display_found && (address == 0x3C || address == 0x3D)) {
      g_display_address = address;
      supported_display_found = true;
    }
  }
  if (found == 0) {
    Serial.println("[OLED] No I2C devices found. Check SDA/SCL, power, and ground.");
    return;
  }
  if (!supported_display_found) {
    Serial.println("[OLED] I2C responded, but no SSD1306 address 0x3C/0x3D was found.");
    return;
  }
  g_display_ready = g_display.begin(SSD1306_SWITCHCAPVCC, g_display_address);
  if (!g_display_ready) {
    Serial.printf("[OLED] Init failed at I2C address 0x%02X (SDA GPIO%u, SCL GPIO%u).\n",
                  g_display_address,
                  GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
    return;
  }
  g_display.clearDisplay();
  g_display.setTextColor(SSD1306_WHITE);
  g_display.setTextSize(1);
  g_display.setCursor(0, 0);
  g_display.println("GUARDIAN SENSOR 1");
  g_display.println("Reading: -- C");
  g_display.println();
  g_display.println("GUARDIAN SENSOR 2");
  g_display.println("Reading: -- C");
  g_display.display();
  Serial.printf("[OLED] SBC-OLED01 ready: SSD1306 128x64, I2C 0x%02X, SDA GPIO%u, SCL GPIO%u.\n",
                g_display_address,
                GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
}

void guardian_display_show_readings(const float *temperatures_c, size_t count,
                                    float guardian_max_c, float alarm_threshold_c) {
  if (!g_display_ready || temperatures_c == nullptr || count == 0) return;

  g_display.clearDisplay();
  g_display.setTextColor(SSD1306_WHITE);
  g_display.setTextSize(1);
  g_display.setCursor(0, 0);
  g_display.println("GUARDIAN SENSOR 1");
  g_display.print("Reading: ");
  if (count > 0 && isfinite(temperatures_c[0])) {
    g_display.print(temperatures_c[0], 2);
    g_display.println(" C");
  } else {
    g_display.println("-- C (no reading)");
  }

  g_display.setCursor(0, 25);
  g_display.println("GUARDIAN SENSOR 2");
  g_display.print("Reading: ");
  if (count > 1 && isfinite(temperatures_c[1])) {
    g_display.print(temperatures_c[1], 2);
    g_display.println(" C");
  } else {
    g_display.println("-- C (no reading)");
  }

  g_display.drawFastHLine(0, 49, GUARDIAN_DISPLAY_WIDTH, SSD1306_WHITE);
  g_display.setCursor(0, 54);
  if (count > 1 && isfinite(temperatures_c[0]) && isfinite(temperatures_c[1]) && isfinite(guardian_max_c)) {
    g_display.print(guardian_max_c >= alarm_threshold_c ? "ALERT  " : "MAX    ");
    g_display.print(guardian_max_c, 1);
    g_display.print(" C");
  } else {
    g_display.print("Waiting for readings");
  }
  g_display.display();
}
