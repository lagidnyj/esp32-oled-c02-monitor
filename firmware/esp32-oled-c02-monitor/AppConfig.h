#pragma once

#include <Arduino.h>

static const char* const WIFI_SSID = "YOUR_WIFI_SSID";
static const char* const WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
static const char* const OTA_PASSWORD = "CHANGE_ME_OTA_PASSWORD";

constexpr uint8_t SCD40_SDA_PIN = 8;
constexpr uint8_t SCD40_SCL_PIN = 9;
constexpr uint8_t OLED_SDA_PIN = 5;
constexpr uint8_t OLED_SCL_PIN = 6;

#define DEBUG_SERIAL Serial
#define PRINT_JSON 1
#define OLED_DISPLAY_ENABLED 1
