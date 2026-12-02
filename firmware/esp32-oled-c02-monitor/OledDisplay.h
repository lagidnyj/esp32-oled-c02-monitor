#pragma once

#include "Scd40Sensor.h"

namespace OledDisplay {
void begin();
void loop(const Scd40Sensor::Reading& reading);
}
