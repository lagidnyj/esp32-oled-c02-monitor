#pragma once

#include <Arduino.h>

namespace NetworkService {
void begin();
void loop();
bool isProvisioning();
const String& provisioningSsid();
const String& provisioningPassword();
bool isConnecting();
bool getSynchronizedUnixTime(uint64_t& unixTimeSeconds);
bool saveWifiCredentials(const String& ssid, const String& password,
                         String& error);
}
