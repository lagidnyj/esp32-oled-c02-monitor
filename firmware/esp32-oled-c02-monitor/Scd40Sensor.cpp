#include "Scd40Sensor.h"

#include <Preferences.h>
#include <SensirionI2cScd4x.h>
#include <Wire.h>

#include <stdio.h>

#include "AppConfig.h"

namespace {
constexpr uint32_t DATA_READY_CHECK_INTERVAL_MS = 250;
constexpr uint32_t SENSOR_RETRY_INTERVAL_MS = 5000;
constexpr uint32_t ERROR_LOG_INTERVAL_MS = 5000;
constexpr uint16_t MAX_SENSOR_ALTITUDE_METERS = 3000;
constexpr char ALTITUDE_PREFERENCES_NAMESPACE[] = "scd40-settings";
constexpr char ALTITUDE_PREFERENCES_KEY[] = "altitude";

SensirionI2cScd4x scd4x;
Preferences preferences;
bool sensorStarted = false;
bool preferencesReady = false;
bool sensorAltitudeApplied = false;
uint32_t lastReadyCheckAt = 0;
uint32_t lastStartAttemptAt = 0;
uint32_t lastErrorLogAt = 0;
uint16_t sensorAltitudeMeters = 0;
bool sensorAltitudeAvailable = false;

void logSensorError(const char* operation, int16_t error) {
  const uint32_t now = millis();
  if (lastErrorLogAt == 0 ||
      now - lastErrorLogAt >= ERROR_LOG_INTERVAL_MS) {
    DEBUG_SERIAL.printf("SCD40 %s failed: %d\n", operation,
                        static_cast<int>(error));
    lastErrorLogAt = now;
  }
}

void loadAltitudeSetting() {
  preferencesReady =
      preferences.begin(ALTITUDE_PREFERENCES_NAMESPACE, false);
  if (!preferencesReady) {
    DEBUG_SERIAL.println("Could not open SCD40 settings in NVS.");
    return;
  }

  if (!preferences.isKey(ALTITUDE_PREFERENCES_KEY)) return;

  const uint16_t storedAltitude =
      preferences.getUShort(ALTITUDE_PREFERENCES_KEY, 0);
  if (storedAltitude > MAX_SENSOR_ALTITUDE_METERS) {
    DEBUG_SERIAL.println("Stored SCD40 altitude is invalid; ignoring it.");
    return;
  }

  sensorAltitudeMeters = storedAltitude;
  sensorAltitudeAvailable = true;
  DEBUG_SERIAL.printf("Loaded SCD40 altitude: %u m\n",
                      static_cast<unsigned>(sensorAltitudeMeters));
}

bool applyAltitudeSetting() {
  if (!sensorAltitudeAvailable || sensorAltitudeApplied) return true;

  const int16_t stopError = scd4x.stopPeriodicMeasurement();
  if (stopError != 0) {
    logSensorError("periodic measurement stop", stopError);
    return false;
  }

  const int16_t altitudeError =
      scd4x.setSensorAltitude(sensorAltitudeMeters);
  if (altitudeError != 0) {
    logSensorError("altitude restore", altitudeError);
    return false;
  }

  sensorAltitudeApplied = true;
  return true;
}

bool startSensor() {
  lastStartAttemptAt = millis();
  if (!applyAltitudeSetting()) return false;

  const int16_t error = scd4x.startPeriodicMeasurement();
  if (error != 0) {
    logSensorError("periodic measurement start", error);
    return false;
  }

  sensorStarted = true;
  DEBUG_SERIAL.println("SCD40 periodic measurement started.");
  return true;
}
}

namespace Scd40Sensor {
void begin() {
  scd4x.begin(Wire, 0x62);
  loadAltitudeSetting();
  startSensor();
}

bool loop(Reading& reading) {
  const uint32_t now = millis();
  if (!sensorStarted) {
    if (now - lastStartAttemptAt < SENSOR_RETRY_INTERVAL_MS) return false;
    startSensor();
    return false;
  }

  if (now - lastReadyCheckAt < DATA_READY_CHECK_INTERVAL_MS) return false;
  lastReadyCheckAt = now;

  bool dataReady = false;
  int16_t error = scd4x.getDataReadyStatus(dataReady);
  if (error != 0) {
    logSensorError("data-ready check", error);
    return false;
  }
  if (!dataReady) return false;

  uint16_t co2Ppm = 0;
  float temperatureC = 0.0f;
  float humidityPercent = 0.0f;
  error = scd4x.readMeasurement(co2Ppm, temperatureC, humidityPercent);
  if (error != 0) {
    logSensorError("measurement read", error);
    return false;
  }
  if (co2Ppm == 0) return false;

  reading.co2Ppm = co2Ppm;
  reading.temperatureC = temperatureC;
  reading.humidityPercent = humidityPercent;
  reading.sampledAt = now;
  reading.valid = true;
  return true;
}

String toJson(const Reading& reading) {
  char json[128];
  if (sensorAltitudeAvailable) {
    snprintf(json, sizeof(json),
             "{\"co2\":%u,\"t\":%.1f,\"h\":%.1f,\"alt\":%u}",
             static_cast<unsigned>(reading.co2Ppm),
             static_cast<double>(reading.temperatureC),
             static_cast<double>(reading.humidityPercent),
             static_cast<unsigned>(sensorAltitudeMeters));
  } else {
    snprintf(json, sizeof(json), "{\"co2\":%u,\"t\":%.1f,\"h\":%.1f}",
             static_cast<unsigned>(reading.co2Ppm),
             static_cast<double>(reading.temperatureC),
             static_cast<double>(reading.humidityPercent));
  }
  return String(json);
}

bool setAltitude(uint16_t altitudeMeters) {
  if (altitudeMeters > MAX_SENSOR_ALTITUDE_METERS) {
    DEBUG_SERIAL.println("SCD40 altitude update rejected: value is out of range.");
    return false;
  }
  if (!sensorStarted) {
    DEBUG_SERIAL.println("SCD40 altitude update rejected: sensor is not running.");
    return false;
  }
  if (!preferencesReady) {
    DEBUG_SERIAL.println("SCD40 altitude update rejected: NVS is unavailable.");
    return false;
  }

  const int16_t stopError = scd4x.stopPeriodicMeasurement();
  if (stopError != 0) {
    logSensorError("periodic measurement stop", stopError);
    return false;
  }
  sensorStarted = false;
  sensorAltitudeApplied = false;

  const int16_t altitudeError = scd4x.setSensorAltitude(altitudeMeters);
  if (altitudeError != 0) {
    logSensorError("altitude update", altitudeError);
    startSensor();
    return false;
  } else {
    sensorAltitudeMeters = altitudeMeters;
    sensorAltitudeAvailable = true;
    sensorAltitudeApplied = true;
  }

  const bool persisted =
      preferences.putUShort(ALTITUDE_PREFERENCES_KEY, altitudeMeters) ==
      sizeof(altitudeMeters);
  if (!persisted) {
    DEBUG_SERIAL.println("Could not persist SCD40 altitude in NVS.");
  }

  return startSensor() && persisted;
}
}
