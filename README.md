# NOVA watch

ESP32-S3 adventure watch with games, music, GPS and a Bluetooth control page.

## Parts
ESP32-S3 N16R8, 1.3" I2C OLED, DS3231, MPU6050 (GY-521), NEO-6M GPS, rotary encoder, buzzer.

## Wiring
| ESP32-S3 | Connects to |
|---|---|
| GPIO 4, 5, 6 | Encoder CLK, DT, SW |
| GPIO 7 | Buzzer |
| GPIO 8, 9 | SDA, SCL (OLED, DS3231, MPU6050) |
| GPIO 17, 18 | GPS TX, GPS RX |
| GPIO 48 | Built-in RGB LED |

MPU6050 AD0 goes to 3V3.

## Libraries
U8g2, RTClib, TinyGPSPlus

## Use
Upload `adventure_watch/adventure_watch.ino`, then open `nova_control.html` in Chrome or Edge.

## Status
Work in progress.
