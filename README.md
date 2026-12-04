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
dedicated to the sensor. The sensor's low-power periodic-measurement mode
produces a new reading about every 30 seconds; the firmware checks data-ready
status every 250 ms and reads CO2, temperature, and relative humidity when
available. The OLED rotates through Wi-Fi/AP status, cloud POST status, and
those three readings every two seconds.

### Wi-Fi transmit power

The ESP32 Arduino `WiFi.setTxPower()` API takes a named `wifi_power_t` preset,
not an arbitrary dBm number. The ESP32 Arduino core 3.1.3 provides these
choices:

`WIFI_POWER_21dBm`, `WIFI_POWER_20_5dBm`, `WIFI_POWER_20dBm`,
`WIFI_POWER_19_5dBm`, `WIFI_POWER_19dBm`, `WIFI_POWER_18_5dBm`,
`WIFI_POWER_17dBm`, `WIFI_POWER_15dBm`, `WIFI_POWER_13dBm`,
`WIFI_POWER_11dBm`, `WIFI_POWER_8_5dBm`, `WIFI_POWER_7dBm`,
`WIFI_POWER_5dBm`, `WIFI_POWER_2dBm`, and `WIFI_POWER_MINUS_1dBm`.

The actual transmit power may be limited by the chip and regional settings, so
a higher preset does not guarantee a stronger or more reliable connection.
Some hardware can become unstable at high settings. On this project the
ESP32-C3 Super Mini board with OLED has shown instability at 19.5 dBm and has
worked in roughly the 11–15 dBm range. That is an observation for this board,
not a general limit for ESP32 devices. The firmware intentionally selects
`WIFI_POWER_11dBm`.

On first boot, connect to the setup Wi-Fi network named `SCD40-<suffix>`. Its
password is `Air-<same-suffix>`; for example, if the SSID ends in `12AB34`,
the password is `Air-12AB34`. The six-character suffix is unique to the board.
The exact SSID and password are also printed to the serial monitor when the AP
starts. Then open `http://192.168.4.1/wifi` to configure Wi-Fi. When connected,
the device serves `web/index.html` and `web/style.css` from LittleFS at `/`.
Both assets are embedded in `WebAssets.h`, installed when missing at startup,
and restored after a browser deletion on the next restart. File management is
available at `/fs`.

`GET /api/data` returns `co2`, `t`, and `h`; it includes `alt` when configured,
the sensor's `temperatureOffset` in degrees Celsius, and a `sampledAt` uptime
timestamp used to distinguish new readings. `POST /api/altitude` accepts an
integer `alt` from 0 to 3000 meters; `POST /api/temperature-offset` accepts an
`offset` from 0 to 20 °C in 0.1 °C increments. Both settings are applied while
the sensor is idle, stored in ESP32 NVS via `Preferences`, and reapplied before
low-power periodic measurement starts after reboot. If no temperature-offset
override is stored, the firmware reads the sensor's current offset while idle.
The page polls every 30 seconds and records only readings with a new sensor
sample timestamp, keeping up to 120 points (about one hour). Links at the
bottom of the page open the LittleFS file browser and Wi-Fi setup. The API also
returns `deviceUptime`, `clockSynchronized`, and `deviceTime` (UTC Unix seconds
when synchronized), so the page can show the device clock and estimate reading
freshness. The green dot means the API responded; sensor data is marked stale
if no new reading arrives within 45 seconds.
The settings area also provides an OLED on/off switch. `POST /api/oled` accepts
`{"enabled":true}` or `{"enabled":false}`, and `GET /api/data` reports the
current `oledEnabled` state. The display turns on at every boot; switching it
off only enables U8g2 power-save and does not stop sensor readings, Wi-Fi, or
cloud reporting. This on/off choice is temporary and is not saved across
restarts.

### Adjusting the SCD40 temperature offset

Make this adjustment after installing the sensor in its final enclosure and
letting it warm up in the selected low-power mode. Put a trusted thermometer
close to the SCD40, allow both readings to settle, then compare them. Avoid
changing the setting while the device is still warming up; the enclosure and
electronics can affect the sensor temperature.

The web field shows the offset currently used by the sensor. You can also read
it in the `temperatureOffset` field of `GET /api/data`. If no value has been
saved in NVS yet, the firmware reads the sensor's current offset while
measurement is stopped and displays that value.

Enter the **total offset** to use, not just the difference you measured. For
example, if the current offset is 4.0 °C, the monitor reads 24.0 °C, and the
reference thermometer reads 22.8 °C, the monitor is 1.2 °C high. Increase the
current offset by 1.2 °C and save 5.2 °C. If the monitor reads lower than the
reference, reduce the current offset by that difference. Recheck after the
next readings settle; small adjustments are fine. The setting accepts 0 to
20 °C in 0.1 °C increments.

SCD40 offset read and write commands only work while the sensor is idle. When
you save, the firmware briefly stops measurement, applies the new offset, then
restarts low-power measurement automatically. This offset corrects the
temperature reading and also affects the reported relative humidity; it does
not adjust CO2. The selected value is saved in NVS and restored at startup.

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