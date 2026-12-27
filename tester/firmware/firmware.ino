// Component tester: sets three voltages, picks the sense resistors and reads two converters. Everything else is tester.py's work.
// Arduino Nano or Uno (5 V). No libraries but Wire. One command a line, one answer a line:
//   ?                        who is there
//   p c b e t relays ms      the four outputs in steps of 1 mV before the amplifiers (0-4095), relays as bits, then a wait
//   m x y cycles             both converters at once. x, y: input pair and range, the high byte of the ADS1115's configuration. Answer: two sums and how many readings
//   v                        the supply before JP1 behind 100k and 33k, and the thermometer's drive to compare it with. Answer: two sums and how many readings
//   w ms                     everything to zero, then a wait
// Three seconds without a command also puts everything to zero, so a program that stops leaves no current in the part.
#include <Wire.h>

const uint8_t DRIVES = 0x60, BASE_SIDE = 0x48, COLLECTOR_SIDE = 0x49, RELAY[4] = {2, 3, 4, 5}, TOGETHER = 6;   // C mid, C bypass, B mid, B bypass. TOGETHER: MCP4728 LDAC
const uint8_t READY[2] = {9, 10};                                         // the converters' ALERT outputs, which only pull down. The board has the wires; nothing here uses them yet
const uint8_t RELAY_MS = 15; // allow for release with flyback diodes, travel and bounce
const uint32_t QUIET = 3000;
uint32_t last = 0; bool live = false; uint8_t closed = 0; char text[48]; uint8_t used = 0;

bool outputs(const uint16_t* v) {                                         // MCP4728 multi-write: internal reference, twice the gain, nothing stored in its EEPROM. All four move at the same moment, when LDAC falls. It falls only after a whole message: half of one moves nothing
  digitalWrite(TOGETHER, HIGH);
  Wire.beginTransmission(DRIVES);
  for (uint8_t k = 0; k < 4; k++) { Wire.write((uint8_t)(0x41 | k << 1)); Wire.write((uint8_t)(0x90 | v[k] >> 8)); Wire.write((uint8_t)(v[k] & 255)); }
  const bool ok = Wire.endTransmission() == 0; if (ok) digitalWrite(TOGETHER, LOW); return ok;
}

void relays(uint8_t bits) { for (uint8_t k = 0; k < 4; k++) digitalWrite(RELAY[k], bits >> k & 1 ? HIGH : LOW); closed = bits; }

bool zero() {
  const uint16_t none[4] = {0, 0, 0, 0};
  const bool ok = outputs(none);
  delay(2);
  if (closed) { relays(0); delay(RELAY_MS); }
  live = !ok;
  return ok;
}

bool converter(uint8_t chip, uint8_t high) {                              // continuous, 860 readings a second, no comparator
  Wire.beginTransmission(chip); Wire.write((uint8_t)1); Wire.write((uint8_t)(high & 0xFE)); Wire.write((uint8_t)0xE3); if (Wire.endTransmission()) return false;
  Wire.beginTransmission(chip); Wire.write((uint8_t)0); return Wire.endTransmission() == 0;
}

bool reading(uint8_t chip, int16_t& v) {
  if (Wire.requestFrom(chip, (uint8_t)2) != 2) return false;
  const uint8_t h = Wire.read(), l = Wire.read(); v = (int16_t)((uint16_t)h << 8 | l); return true;
}

void measure(uint8_t x, uint8_t y, uint16_t cycles) {                     // whole cycles of 50 Hz, 16 readings each, so mains hum averages out
  if (!converter(BASE_SIDE, x) || !converter(COLLECTOR_SIDE, y)) { Serial.println(F("error converter")); return; }
  delay(3); int32_t a = 0, b = 0; bool full = false; const uint16_t n = cycles*16; uint32_t next = micros();
  for (uint16_t k = 0; k < n; k++) {
    int16_t p, q; if (!reading(BASE_SIDE, p) || !reading(COLLECTOR_SIDE, q)) { Serial.println(F("error converter")); return; }
    a += p; b += q; full |= p == 32767 || p == -32768 || q == 32767 || q == -32768;
    next += 1250; while ((int32_t)(micros()-next) < 0) {}
  }
  Serial.print(F("m ")); Serial.print(a); Serial.print(' '); Serial.print(b); Serial.print(' '); Serial.print(n); Serial.print(' '); Serial.println(full ? 1 : 0);
}

void obey(char* s) {
  long v[6]; uint8_t n = 0; char* t = s+1;
  while (n < 6) { char* end; const long x = strtol(t, &end, 10); if (end == t) break; v[n++] = x; t = end; }
  if (s[0] == '?') Serial.println(F("pedal-box-tester 2"));
  else if (s[0] == 'p' && n == 6) {
    uint16_t out[4]; for (uint8_t k = 0; k < 4; k++) out[k] = (uint16_t)constrain(v[k], 0L, 4095L);
    if (v[4] < 0 || v[4] > 15 || (v[4]&3)==3 || (v[4]&12)==12) { zero(); Serial.println(F("error range")); return; }
    if ((uint8_t)v[4] != closed) {
      if (!zero()) { Serial.println(F("error outputs")); return; }
      if (v[4]) { relays((uint8_t)v[4]); delay(RELAY_MS); }
    }
    live = true;
    if (!outputs(out)) { zero(); Serial.println(F("error outputs")); return; }
    delay((uint32_t)constrain(v[5], 0L, 2000L)); Serial.println(F("ok"));
  }
  else if (s[0] == 'm' && n == 3) measure((uint8_t)v[0], (uint8_t)v[1], (uint16_t)constrain(v[2], 1L, 50L));
  else if (s[0] == 'v' && n == 0) {                                       // about a cycle of 50 Hz
    long a = 0, b = 0; for (uint8_t k = 0; k < 90; k++) { a += analogRead(A0); b += analogRead(A1); }
    Serial.print(F("v ")); Serial.print(a); Serial.print(' '); Serial.print(b); Serial.print(' '); Serial.println(90);
  }
  else if (s[0] == 'w' && n == 1) { const bool ok = zero(); delay((uint32_t)constrain(v[0], 0L, 20000L)); Serial.println(ok ? F("ok") : F("error outputs")); }
  else Serial.println(F("error command"));
}

void setup() {
  for (uint8_t k = 0; k < 4; k++) { digitalWrite(RELAY[k], LOW); pinMode(RELAY[k], OUTPUT); }
  digitalWrite(TOGETHER, LOW); pinMode(TOGETHER, OUTPUT); for (uint8_t k = 0; k < 2; k++) pinMode(READY[k], INPUT_PULLUP);
  Serial.begin(115200); Wire.begin(); Wire.setClock(400000);
  Wire.setWireTimeout(25000, true);                                       // microseconds. Without it a stuck bus stops the Nano for good, with the relays closed. Needs the AVR core 1.8.3 or later: an older one stops with an error here, which is better than leaving it out
  zero();
}

void loop() {
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c == '\n') { text[used] = 0; if (used) obey(text); used = 0; last = millis(); }
    else if (c != '\r') { if (used < sizeof text-1) text[used++] = c; }
  }
  if (live && millis()-last > QUIET) zero();
}
