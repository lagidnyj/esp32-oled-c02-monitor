#include "FileManager.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Update.h>
#include <WebServer.h>
#include <math.h>
#include <string.h>

#include "AppConfig.h"
#include "NetworkService.h"
#include "OledDisplay.h"
#include "Scd40Sensor.h"
#include "WebAssets.h"

namespace {
constexpr size_t MAX_PREVIEW_BYTES = 8192;
WebServer server(80);
File uploadFile;
bool uploadFailed = false;
String uploadError;
String telemetryJson = "{}";
uint32_t telemetrySampledAt = 0;
bool telemetryAvailable = false;

String htmlEscape(const String& value) {
  String escaped;
  escaped.reserve(value.length());
  for (size_t i = 0; i < value.length(); ++i) {
    switch (value[i]) {
      case '&': escaped += F("&amp;"); break;
      case '<': escaped += F("&lt;"); break;
      case '>': escaped += F("&gt;"); break;
      case '"': escaped += F("&quot;"); break;
      case '\'': escaped += F("&#39;"); break;
      default: escaped += value[i]; break;
    }
  }
  return escaped;
}

String normalizedPath(const String& value) {
  String path = value;
  path.trim();
  if (path.length() == 0) return String();
  if (!path.startsWith("/")) path = "/" + path;
  if (path.indexOf("..") >= 0 || path.indexOf('\\') >= 0) return String();
  return path;
}

bool otaEnabled() {
  return OTA_PASSWORD[0] != '\0' &&
         strcmp(OTA_PASSWORD, "CHANGE_ME_OTA_PASSWORD") != 0 &&
         strlen(OTA_PASSWORD) >= 16;
}

bool authenticateOta() {
  if (!otaEnabled()) {
    server.send(503, "text/plain", "OTA is disabled; configure OTA_PASSWORD.");
    return false;
  }
  if (!server.authenticate("vendor", OTA_PASSWORD)) {
    server.requestAuthentication();
    return false;
  }
  return true;
}

void handleRoot() {
  File file = LittleFS.open("/index.html", "r");
  if (!file) {
    server.send(404, "text/plain", "index.html is not present in LittleFS.");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.streamFile(file, "text/html");
  file.close();
}

void handleWifiSetup() {
  String page =
      "<!doctype html><html><meta name='viewport' content='width=device-width'>"
      "<title>Wi-Fi setup</title><h1>Wi-Fi setup</h1>";
  if (NetworkService::isProvisioning()) {
    page += "<p>Connect to <strong>" +
            htmlEscape(NetworkService::provisioningSsid()) +
            "</strong>, then submit your router credentials here.</p>";
  }
  page +=
      "<form method='post' action='/wifi/save'>"
      "<label>SSID <input name='ssid' maxlength='32' required></label><br>"
      "<label>Password <input name='password' type='password' maxlength='63'></label><br>"
      "<button type='submit'>Save and restart</button></form></html>";
  server.send(200, "text/html", page);
}

void handleWifiSetupSave() {
  String error;
  if (!NetworkService::saveWifiCredentials(server.arg("ssid"),
                                           server.arg("password"), error)) {
    server.send(400, "text/plain", error);
    return;
  }
  server.send(200, "text/html",
              "<!doctype html><html><p>Credentials saved; restarting.</p></html>");
}

void handleOtaPage() {
  if (!authenticateOta()) return;
  server.send(
      200, "text/html",
      "<!doctype html><html><meta name='viewport' content='width=device-width'>"
      "<title>Firmware update</title><h1>Firmware update</h1>"
      "<form method='post' action='/update' enctype='multipart/form-data'>"
      "<input type='file' name='firmware' accept='.bin' required>"
      "<button type='submit'>Upload</button></form></html>");
}

void handleOtaUpload() {
  if (!otaEnabled() || !server.authenticate("vendor", OTA_PASSWORD)) {
    return;
  }
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    DEBUG_SERIAL.printf("OTA update started: %s\n", upload.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      Update.printError(DEBUG_SERIAL);
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      Update.printError(DEBUG_SERIAL);
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (Update.end(true)) {
      DEBUG_SERIAL.printf("OTA update complete: %u bytes\n",
                          static_cast<unsigned>(upload.totalSize));
    } else {
      Update.printError(DEBUG_SERIAL);
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    DEBUG_SERIAL.println("OTA update aborted.");
  }
}

void handleOtaUploadComplete() {
  if (!authenticateOta()) return;
  if (!Update.hasError()) {
    server.send(200, "text/plain", "Firmware accepted; restarting.");
    delay(250);
    ESP.restart();
  } else {
    server.send(500, "text/plain", "Firmware update failed.");
  }
}

void handleTelemetry() {
  server.sendHeader("Cache-Control", "no-store");
  DynamicJsonDocument response(512);
  if (!telemetryAvailable) {
    response["error"] = "Sensor data is not available yet.";
    response["sensorAvailable"] = false;
  } else {
    const DeserializationError parseError =
        deserializeJson(response, telemetryJson);
    if (parseError) {
      server.send(500, "application/json",
                  "{\"error\":\"Could not prepare sensor data.\"}");
      return;
    }
    response["sensorAvailable"] = true;
    response["sampledAt"] = telemetrySampledAt;
    float temperatureOffsetC = 0.0f;
    if (Scd40Sensor::getTemperatureOffset(temperatureOffsetC)) {
      response["temperatureOffset"] = temperatureOffsetC;
    }
  }

  response["deviceUptime"] = millis();
  response["oledEnabled"] = OledDisplay::isEnabled();
  uint64_t unixTimeSeconds = 0;
  const bool clockSynchronized =
      NetworkService::getSynchronizedUnixTime(unixTimeSeconds);
  response["clockSynchronized"] = clockSynchronized;
  if (clockSynchronized) {
    response["deviceTime"] = unixTimeSeconds;
  }

  String responseJson;
  serializeJson(response, responseJson);
  server.send(telemetryAvailable ? 200 : 503, "application/json",
              responseJson);
}

void handleOledUpdate() {
  DynamicJsonDocument request(64);
  const DeserializationError parseError =
      deserializeJson(request, server.arg("plain"));
  if (parseError || !request["enabled"].is<bool>()) {
    server.send(400, "application/json",
                "{\"error\":\"Request body must contain a boolean enabled.\"}");
    return;
  }

  if (!OledDisplay::setEnabled(request["enabled"].as<bool>())) {
    server.send(503, "application/json",
                "{\"error\":\"OLED is not initialized.\"}");
    return;
  }

  server.send(200, "application/json",
              String("{\"enabled\":") +
                  (OledDisplay::isEnabled() ? "true}" : "false}"));
}

void handleAltitudeUpdate() {
  DynamicJsonDocument request(128);
  const DeserializationError parseError =
      deserializeJson(request, server.arg("plain"));
  if (parseError || !request["alt"].is<int>()) {
    server.send(400, "application/json",
                "{\"error\":\"Request body must contain an integer alt.\"}");
    return;
  }

  const int altitude = request["alt"].as<int>();
  if (altitude < 0 || altitude > 3000) {
    server.send(400, "application/json",
                "{\"error\":\"alt must be between 0 and 3000 meters.\"}");
    return;
  }

  if (!Scd40Sensor::setAltitude(static_cast<uint16_t>(altitude))) {
    server.send(500, "application/json",
                "{\"error\":\"SCD40 altitude update failed.\"}");
    return;
  }

  server.send(200, "application/json",
              "{\"alt\":" + String(altitude) + "}");
}

void handleTemperatureOffsetUpdate() {
  DynamicJsonDocument request(128);
  const DeserializationError parseError =
      deserializeJson(request, server.arg("plain"));
  if (parseError || !request["offset"].is<float>()) {
    server.send(400, "application/json",
                "{\"error\":\"Request body must contain a numeric offset.\"}");
    return;
  }

  const float offsetC = request["offset"].as<float>();
  const float offsetTenths = offsetC * 10.0f;
  if (!isfinite(offsetC) || offsetC < 0.0f || offsetC > 20.0f ||
      fabsf(offsetTenths - roundf(offsetTenths)) > 0.001f) {
    server.send(400, "application/json",
                "{\"error\":\"offset must be 0 to 20 C in 0.1 C increments.\"}");
    return;
  }

  if (!Scd40Sensor::setTemperatureOffset(offsetC)) {
    server.send(500, "application/json",
                "{\"error\":\"SCD40 temperature offset update failed.\"}");
    return;
  }

  server.send(200, "application/json",
              "{\"temperatureOffset\":" + String(offsetC, 1) + "}");
}

void handleFileList() {
  String page =
      "<!doctype html><html><meta name='viewport' content='width=device-width'>"
      "<title>LittleFS files</title><h1>LittleFS files</h1>"
      "<form method='post' action='/fs/upload' enctype='multipart/form-data'>"
      "<input type='file' name='file' required><button>Upload</button></form><ul>";
  File root = LittleFS.open("/");
  if (!root || !root.isDirectory()) {
    server.send(500, "text/plain", "Could not open the LittleFS root directory.");
    return;
  }
  File file = root.openNextFile();
  while (file) {
    const String path = file.name();
    const String safePath = htmlEscape(path);
    page += "<li>" + safePath + " (" + String(file.size()) +
            " bytes) <a href='/fs/view?path=" + safePath +
            "'>preview</a> <a href='/fs/download?path=" + safePath +
            "'>download</a> <form style='display:inline' method='post' "
            "action='/fs/delete'><input type='hidden' name='path' value='" +
            safePath + "'><button>delete</button></form></li>";
    file.close();
    file = root.openNextFile();
  }
  root.close();
  page += "</ul><p><a href='/'>Home</a> | <a href='/wifi'>Wi-Fi setup</a> | "
          "<a href='/update'>Firmware update</a></p></html>";
  server.send(200, "text/html", page);
}

void handleFileView() {
  const String path = normalizedPath(server.arg("path"));
  if (path.length() == 0) {
    server.send(400, "text/plain", "A valid file path is required.");
    return;
  }
  File file = LittleFS.open(path, "r");
  if (!file || file.isDirectory()) {
    server.send(404, "text/plain", "File not found.");
    return;
  }
  if (file.size() > MAX_PREVIEW_BYTES) {
    file.close();
    server.send(413, "text/plain", "Preview is limited to 8 KiB.");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.streamFile(file, "text/plain");
  file.close();
}

void handleFileDownload() {
  const String path = normalizedPath(server.arg("path"));
  if (path.length() == 0) {
    server.send(400, "text/plain", "A valid file path is required.");
    return;
  }
  File file = LittleFS.open(path, "r");
  if (!file || file.isDirectory()) {
    server.send(404, "text/plain", "File not found.");
    return;
  }
  server.sendHeader("Content-Disposition",
                    "attachment; filename=\"" + path.substring(path.lastIndexOf('/') + 1) + "\"");
  server.streamFile(file, "application/octet-stream");
  file.close();
}

void handleFileDelete() {
  const String path = normalizedPath(server.arg("path"));
  if (path.length() == 0 || path == "/") {
    server.send(400, "text/plain", "A valid file path is required.");
    return;
  }
  if (!LittleFS.exists(path)) {
    server.send(404, "text/plain", "File not found.");
    return;
  }
  if (!LittleFS.remove(path)) {
    server.send(500, "text/plain", "Could not delete the file.");
    return;
  }
  server.sendHeader("Location", "/fs");
  server.send(303, "text/plain", "File deleted.");
}

void handleFileUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    uploadFailed = false;
    uploadError = "";
    const String uploadedPath = normalizedPath(upload.filename);
    if (uploadedPath.length() == 0 || uploadedPath == "/") {
      uploadFailed = true;
      uploadError = "Invalid file name.";
      return;
    }
    uploadFile = LittleFS.open(uploadedPath, "w");
    if (!uploadFile) {
      uploadFailed = true;
      uploadError = "Could not create the file.";
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!uploadFailed &&
        uploadFile.write(upload.buf, upload.currentSize) != upload.currentSize) {
      uploadFailed = true;
      uploadError = "Could not write the complete file.";
    }
  } else if (upload.status == UPLOAD_FILE_END ||
             upload.status == UPLOAD_FILE_ABORTED) {
    if (uploadFile) uploadFile.close();
    if (upload.status == UPLOAD_FILE_ABORTED) {
      uploadFailed = true;
      uploadError = "Upload was aborted.";
    }
  }
}

void handleFileUploadComplete() {
  if (uploadFailed) {
    server.send(500, "text/plain", uploadError);
    return;
  }
  server.sendHeader("Location", "/fs");
  server.send(303, "text/plain", "File uploaded.");
}

void handleNotFound() {
  String path = normalizedPath(server.uri());
  if (path.length() == 0 || !LittleFS.exists(path)) {
    server.send(404, "text/plain", "Not found.");
    return;
  }
  File file = LittleFS.open(path, "r");
  if (!file || file.isDirectory()) {
    server.send(404, "text/plain", "Not found.");
    return;
  }
  String contentType = "application/octet-stream";
  if (path.endsWith(".html")) contentType = "text/html";
  else if (path.endsWith(".css")) contentType = "text/css";
  else if (path.endsWith(".js")) contentType = "application/javascript";
  else if (path.endsWith(".json")) contentType = "application/json";
  else if (path.endsWith(".svg")) contentType = "image/svg+xml";
  server.sendHeader("Cache-Control", "no-store");
  server.streamFile(file, contentType);
  file.close();
}

void setupLittleFS() {
//  if (!LittleFS.begin()) {
//    DEBUG_PRINTLN("LittleFS Mount Failed");
//    return;
//  }
//  DEBUG_PRINTLN("LittleFS Mounted Successfully");

if (!LittleFS.begin()) {
    Serial.println("LittleFS mount failed, formatting...");
    if (LittleFS.format()) {
        Serial.println("LittleFS formatted successfully.");
        if (LittleFS.begin()) {
            Serial.println("LittleFS mounted successfully.");
        }
    }
}


}

void restoreWebAsset(const char* path, const char* content, size_t length) {
  if (LittleFS.exists(path)) return;

  File file = LittleFS.open(path, "w");
  if (!file) {
    DEBUG_SERIAL.printf("Could not create LittleFS asset %s.\n", path);
    return;
  }
  const size_t written =
      file.write(reinterpret_cast<const uint8_t*>(content), length);
  file.close();
  if (written != length) {
    DEBUG_SERIAL.printf("Could not write the complete LittleFS asset %s.\n",
                        path);
  }
}

void restoreWebAssets() {
  restoreWebAsset("/index.html", WEB_INDEX_HTML, sizeof(WEB_INDEX_HTML) - 1);
  restoreWebAsset("/style.css", WEB_STYLE_CSS, sizeof(WEB_STYLE_CSS) - 1);
}
}

namespace FileManager {
void begin() {
  setupLittleFS();
  restoreWebAssets();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/wifi", HTTP_GET, handleWifiSetup);
  server.on("/wifi/save", HTTP_POST, handleWifiSetupSave);
  server.on("/update", HTTP_GET, handleOtaPage);
  server.on("/update", HTTP_POST, handleOtaUploadComplete, handleOtaUpload);
  server.on("/data", HTTP_GET, handleTelemetry);
  server.on("/fdata", HTTP_GET, handleTelemetry);
  server.on("/api/data", HTTP_GET, handleTelemetry);
  server.on("/api/oled", HTTP_POST, handleOledUpdate);
  server.on("/api/altitude", HTTP_POST, handleAltitudeUpdate);
  server.on("/api/temperature-offset", HTTP_POST,
            handleTemperatureOffsetUpdate);
  server.on("/fs", HTTP_GET, handleFileList);
  server.on("/fs/view", HTTP_GET, handleFileView);
  server.on("/fs/download", HTTP_GET, handleFileDownload);
  server.on("/fs/delete", HTTP_POST, handleFileDelete);
  server.on("/fs/upload", HTTP_POST, handleFileUploadComplete, handleFileUpload);
  server.onNotFound(handleNotFound);
  server.begin();
}

void loop() {
  server.handleClient();
}

void setTelemetryJson(const String& value, uint32_t sampledAt) {
  telemetryJson = value;
  telemetrySampledAt = sampledAt;
  telemetryAvailable = true;
}
}
