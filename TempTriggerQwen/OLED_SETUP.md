# SBC-OLED01 setup

The guardian sketch drives the SBC-OLED01 as an SSD1306 128x64 I2C display and refreshes it with both guardian sensor readings once per sensor scan.

## Wiring

| SBC-OLED01 | ESP32 Dev Module |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| SDA | GPIO23 |
| SCL | GPIO32 |

Use the 3.3 V supply so the I2C logic levels match the ESP32. The sketch uses I2C address `0x3C` by default. On the SBC-OLED01 this can be changed to `0x3D` using the address-select resistor on the display board.

GPIO32 is now the display's SCL line, so the buzzer output was moved to GPIO4. Connect the buzzer signal to GPIO4.

## Arduino IDE libraries

Install these from **Sketch > Include Library > Manage Libraries**:

- **Adafruit SSD1306**
- **Adafruit GFX Library**

The display always shows labeled rows for Guardian Sensor 1 and Guardian Sensor 2, plus the latest maximum and alert state when both readings are valid. A missing sensor is shown as `-- C` while the other sensor can still display its current reading. Check the sensor data line on GPIO33 if either reading is missing.

I2C pins and display address are configured in `guardian_display_config.h`.
