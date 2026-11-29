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

The display shows the latest two guardian readings and whether the maximum has reached the 30 °C alert threshold. If the sensors are not detected, it displays the detected/expected count and the sensor data pin to check (GPIO33).

I2C pins and display address are configured in `guardian_display_config.h`.
