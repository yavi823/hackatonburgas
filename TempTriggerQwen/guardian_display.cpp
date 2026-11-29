#include "guardian_display.h"

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <Wire.h>

#include "guardian_display_config.h"

static Adafruit_SSD1306 g_display(GUARDIAN_DISPLAY_WIDTH, GUARDIAN_DISPLAY_HEIGHT, &Wire, -1);
static bool g_display_ready = false;

void guardian_display_init() {
  Wire.begin(GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
  Wire.setClock(100000);
  g_display_ready = g_display.begin(SSD1306_SWITCHCAPVCC, GUARDIAN_DISPLAY_I2C_ADDRESS);
  if (!g_display_ready) {
    Serial.printf("[OLED] Init failed at I2C address 0x%02X (SDA GPIO%u, SCL GPIO%u).\n",
                  GUARDIAN_DISPLAY_I2C_ADDRESS,
                  GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
    return;
  }
  g_display.clearDisplay();
  g_display.setTextColor(SSD1306_WHITE);
  g_display.setTextSize(1);
  g_display.setCursor(0, 0);
  g_display.println("Guardian temperature");
  g_display.println();
  g_display.println("Waiting for sensors...");
  g_display.display();
  Serial.printf("[OLED] SBC-OLED01 ready: SSD1306 128x64, I2C 0x%02X, SDA GPIO%u, SCL GPIO%u.\n",
                GUARDIAN_DISPLAY_I2C_ADDRESS,
                GUARDIAN_DISPLAY_SDA_PIN, GUARDIAN_DISPLAY_SCL_PIN);
}

void guardian_display_show_readings(const float *temperatures_c, size_t count,
                                    float guardian_max_c, float alarm_threshold_c) {
  if (!g_display_ready || temperatures_c == nullptr || count < 2) return;

  g_display.clearDisplay();
  g_display.setTextColor(SSD1306_WHITE);
  g_display.setTextSize(1);
  g_display.setCursor(0, 0);
  g_display.println("GUARDIAN SENSORS");
  g_display.drawFastHLine(0, 10, GUARDIAN_DISPLAY_WIDTH, SSD1306_WHITE);

  g_display.setCursor(0, 17);
  g_display.print("Sensor 1: ");
  g_display.print(temperatures_c[0], 2);
  g_display.println(" C");

  g_display.setCursor(0, 31);
  g_display.print("Sensor 2: ");
  g_display.print(temperatures_c[1], 2);
  g_display.println(" C");

  g_display.drawFastHLine(0, 45, GUARDIAN_DISPLAY_WIDTH, SSD1306_WHITE);
  g_display.setCursor(0, 52);
  g_display.print(guardian_max_c >= alarm_threshold_c ? "ALERT" : "NORMAL");
  g_display.print("  max ");
  g_display.print(guardian_max_c, 1);
  g_display.print(" C");
  g_display.display();
}

void guardian_display_show_sensor_error(size_t found, size_t expected) {
  if (!g_display_ready) return;
  g_display.clearDisplay();
  g_display.setTextColor(SSD1306_WHITE);
  g_display.setTextSize(1);
  g_display.setCursor(0, 0);
  g_display.println("GUARDIAN SENSORS");
  g_display.drawFastHLine(0, 10, GUARDIAN_DISPLAY_WIDTH, SSD1306_WHITE);
  g_display.setCursor(0, 22);
  g_display.print("Found ");
  g_display.print((unsigned)found);
  g_display.print(" / ");
  g_display.print((unsigned)expected);
  g_display.setCursor(0, 38);
  g_display.println("Check GPIO33 wiring");
  g_display.display();
}
