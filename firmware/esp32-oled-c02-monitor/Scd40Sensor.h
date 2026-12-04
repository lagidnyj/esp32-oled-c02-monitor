#pragma once

#include <Arduino.h>

namespace Scd40Sensor {
struct Reading {
  uint16_t co2Ppm = 0;
  float temperatureC = 0.0f;
  float humidityPercent = 0.0f;
  bool valid = false;
  uint32_t sampledAt = 0;
};

void begin();
bool loop(Reading& reading);
String toJson(const Reading& reading);
bool setAltitude(uint16_t altitudeMeters);
bool setTemperatureOffset(float temperatureOffsetC);
bool getTemperatureOffset(float& temperatureOffsetC);
}
