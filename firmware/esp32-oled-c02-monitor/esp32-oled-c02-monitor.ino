#include <Arduino.h>
#include <Wire.h>

#include "AppConfig.h"
#include "CloudReporter.h"
#include "FileManager.h"
#include "NetworkService.h"
#include "OledDisplay.h"
#include "Scd40Sensor.h"

static Scd40Sensor::Reading reading;

void setup() {
  DEBUG_SERIAL.begin(115200);
  delay(1000);
  DEBUG_SERIAL.println("\nSCD40 air quality monitor");

  Wire.begin(SCD40_SDA_PIN, SCD40_SCL_PIN);
  NetworkService::begin();
  FileManager::begin();
  CloudReporter::begin();
  OledDisplay::begin();
  Scd40Sensor::begin();
}

void loop() {
  NetworkService::loop();
  FileManager::loop();

  if (Scd40Sensor::loop(reading)) {
    const String telemetryJson = Scd40Sensor::toJson(reading);
    FileManager::setTelemetryJson(telemetryJson, reading.sampledAt);
    if (PRINT_JSON) DEBUG_SERIAL.println(telemetryJson);
    CloudReporter::maybeSendUpdate(telemetryJson);
  }

  OledDisplay::loop(reading);
  delay(20);
}
