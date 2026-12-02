# ESP32 OLED CO2 monitor

First-stage Arduino IDE firmware draft for an ESP32-C3 HW-675 board, a
Sensirion SCD40, and its 72x40 SSD1306 OLED.

## Firmware

Open `firmware/esp32-oled-c02-monitor/esp32-oled-c02-monitor.ino` in Arduino
IDE. Install the **Sensirion I2C SCD4x**, **U8g2**, and **ArduinoJson 6**
libraries. Select the board profile matching the ESP32-C3 module, enable USB
CDC on boot when using USB serial, and select the sketch's custom
`partitions.csv` partition scheme. The table is for 4 MiB flash and provides
two 1.75 MiB OTA application slots plus a 448 KiB LittleFS area; confirm the
compiled image fits an OTA slot.

The SCD40 uses hardware I2C on SDA GPIO 8 and SCL GPIO 9 at address `0x62`.
The OLED uses SDA GPIO 5, SCL GPIO 6, and address `0x3C`; it uses U8g2
software-I2C because the ESP32-C3 has one hardware I2C controller, which stays
dedicated to the sensor. The sensor's periodic-measurement mode produces a new
reading about every five seconds; the firmware checks data-ready status every
250 ms and reads CO2, temperature, and relative humidity when available. The
OLED rotates through Wi-Fi/AP status, cloud POST status, and those three
readings every two seconds.

On first boot, connect to the password-protected `SCD40-<suffix>` setup AP and
open `http://192.168.4.1/wifi` to configure Wi-Fi. When connected, the device
serves `web/index.html` and `web/style.css` from LittleFS at `/`. Both assets
are embedded in `WebAssets.h`, installed when missing at startup, and restored
after a browser deletion on the next restart. File management is available at
`/fs`.

`GET /api/data` returns `co2`, `t`, and `h`; once sensor data is available, it
includes the saved `alt` value when an altitude is configured. `POST /api/altitude`
accepts an integer `alt` from 0 to 3000 meters, stops periodic measurement,
sets the sensor altitude, then restarts measurement. The setting is stored in
ESP32 NVS via
`Preferences` and reapplied before periodic measurement starts after reboot.
The page polls every five seconds and keeps up to 720 history points.

OTA is available at `/update` after replacing `OTA_PASSWORD` in `AppConfig.h`
with a password of at least 16 characters. Cloud reporting is disabled by
default; copy `config.json.example` to `config.json`, fill in the HTTPS URL,
device ID, and token, set `cloud_enabled` to `true`, and upload it through
`/fs`. Keep the populated config private because it contains the device token.
The cloud interval defaults to 60 seconds and accepts 60-180 seconds.

The setup page and filesystem manager have no login; OTA uses HTTP Basic Auth
over plain HTTP. The cloud client follows the reference behavior and disables
TLS certificate verification. Use these features only on trusted networks.
The filesystem initialization intentionally retains the reference project's
format-on-mount-failure workaround.

Calibration controls are not part of this firmware stage.