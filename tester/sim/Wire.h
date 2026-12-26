#pragma once
#include "Arduino.h"
#define WIRE_HAS_TIMEOUT 1
struct Bus { void begin() {} void setClock(uint32_t) {} void setWireTimeout(uint32_t us, bool) { limit = us; } uint32_t limit = 0; void beginTransmission(uint8_t); void write(uint8_t); uint8_t endTransmission(); uint8_t requestFrom(uint8_t, uint8_t); uint8_t read(); };
extern Bus Wire;
