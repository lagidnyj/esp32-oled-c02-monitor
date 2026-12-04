#include "OledDisplay.h"

#include <U8g2lib.h>
#include <WiFi.h>
#include <Wire.h>

#include <stdio.h>

#include "AppConfig.h"
#include "CloudReporter.h"
#include "NetworkService.h"

namespace {
constexpr uint8_t OLED_I2C_ADDRESS = 0x3C;
constexpr uint32_t PAGE_INTERVAL_MS = 2000;
constexpr uint8_t WIFI_PAGE = 0;
constexpr uint8_t CLOUD_PAGE = 1;
constexpr uint8_t CO2_PAGE = 2;
constexpr uint8_t TEMP_PAGE = 3;
constexpr uint8_t HUMIDITY_PAGE = 4;
constexpr uint8_t PAGE_COUNT = 5;

U8G2_SSD1306_72X40_ER_F_SW_I2C display(
    U8G2_R0, OLED_SCL_PIN, OLED_SDA_PIN, U8X8_PIN_NONE);
uint8_t currentPage = 0;
uint32_t lastPageAt = 0;
bool initialized = false;
bool enabled = true;
Scd40Sensor::Reading latestReading;

void drawCentered(const char* text, uint8_t baseline) {
  const int16_t width = display.getStrWidth(text);
  const int16_t x = width < 72 ? (72 - width) / 2 : 0;
  display.drawStr(x, baseline, text);
}

void showWifiPage() {
  display.clearBuffer();
  display.setFont(u8g2_font_7x13_tf);

  if (NetworkService::isProvisioning()) {
    display.setFont(u8g2_font_4x6_tf);
    drawCentered("WIFI SETUP", 6);
    drawCentered(NetworkService::provisioningSsid().c_str(), 16);
    drawCentered(NetworkService::provisioningPassword().c_str(), 26);
    drawCentered(WiFi.softAPIP().toString().c_str(), 36);
  } else if (WiFi.status() == WL_CONNECTED) {
    drawCentered("WIFI IP", 14);
    display.setFont(u8g2_font_5x7_tf);
    drawCentered(WiFi.localIP().toString().c_str(), 29);
  } else if (NetworkService::isConnecting()) {
    drawCentered("WIFI", 21);
    drawCentered("CONNECTING", 33);
  } else {
    drawCentered("WIFI FAULT", 22);
  }

  display.sendBuffer();
}

void showCloudPage() {
  display.clearBuffer();
  display.setFont(u8g2_font_7x13_tf);
  drawCentered("CLOUD", 9);
  switch (CloudReporter::status()) {
    case CloudReporter::Status::NotConfigured:
      drawCentered("NOT", 21);
      drawCentered("CONFIGURED", 33);
      break;
    case CloudReporter::Status::Waiting:
      drawCentered("WAITING", 29);
      break;
    case CloudReporter::Status::Ok:
      drawCentered("200 OK", 29);
      break;
    case CloudReporter::Status::Error:
      drawCentered("SEND", 21);
      drawCentered("ERROR", 33);
      break;
  }
  display.sendBuffer();
}

void showReadingPage(const Scd40Sensor::Reading& reading) {
  display.clearBuffer();
  display.setFont(u8g2_font_7x13_tf);

  char value[24];
  if (currentPage == CO2_PAGE) {
    drawCentered("CO2", 12);
    if (reading.valid) {
      snprintf(value, sizeof(value), "%u ppm",
               static_cast<unsigned>(reading.co2Ppm));
    } else {
      snprintf(value, sizeof(value), "WAITING");
    }
  } else if (currentPage == TEMP_PAGE) {
    drawCentered("TEMP", 12);
    if (reading.valid) {
      snprintf(value, sizeof(value), "%.1f C",
               static_cast<double>(reading.temperatureC));
    } else {
      snprintf(value, sizeof(value), "WAITING");
    }
  } else {
    drawCentered("HUMIDITY", 12);
    if (reading.valid) {
      snprintf(value, sizeof(value), "%.1f %%",
               static_cast<double>(reading.humidityPercent));
    } else {
      snprintf(value, sizeof(value), "WAITING");
    }
  }

  display.setFont(u8g2_font_7x13_tf);
  drawCentered(value, 30);
  display.sendBuffer();
}

void showPage(const Scd40Sensor::Reading& reading) {
  if (currentPage == WIFI_PAGE) {
    showWifiPage();
  } else if (currentPage == CLOUD_PAGE) {
    showCloudPage();
  } else {
    showReadingPage(reading);
  }
}

}

namespace OledDisplay {
void begin() {
#if OLED_DISPLAY_ENABLED
  display.setI2CAddress(OLED_I2C_ADDRESS << 1);
  if (!display.begin()) {
    DEBUG_SERIAL.println("OLED initialization failed.");
    return;
  }
  initialized = true;
  enabled = true;
  display.setPowerSave(0);
  lastPageAt = millis();
  latestReading = Scd40Sensor::Reading{};
  showPage(latestReading);
#endif
}

void loop(const Scd40Sensor::Reading& reading) {
#if OLED_DISPLAY_ENABLED
  if (!initialized) return;
  latestReading = reading;
  if (!enabled) return;

  const uint32_t now = millis();
  if (now - lastPageAt < PAGE_INTERVAL_MS) return;

  const uint32_t elapsedPages = (now - lastPageAt) / PAGE_INTERVAL_MS;
  currentPage = (currentPage + elapsedPages) % PAGE_COUNT;
  lastPageAt += elapsedPages * PAGE_INTERVAL_MS;
  showPage(reading);
#else
  (void)reading;
#endif
}

bool setEnabled(bool requestedEnabled) {
#if OLED_DISPLAY_ENABLED
  if (!initialized) return false;
  if (enabled == requestedEnabled) return true;

  display.setPowerSave(requestedEnabled ? 0 : 1);
  enabled = requestedEnabled;
  if (enabled) {
    lastPageAt = millis();
    showPage(latestReading);
  }
  return true;
#else
  (void)requestedEnabled;
  return false;
#endif
}

bool isEnabled() {
#if OLED_DISPLAY_ENABLED
  return initialized && enabled;
#else
  return false;
#endif
}
}
