// Just enough of an Arduino for the firmware to run on the PC, on a simulated board. The clock is simulated too, so waits take no time.
#pragma once
#include <cstdint>
#include <cstdlib>
#define F(x) x
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define A0 14
#define A1 15
#define constrain(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
void pinMode(uint8_t, uint8_t); void digitalWrite(uint8_t, uint8_t); void delay(uint32_t); uint32_t micros(); int analogRead(uint8_t); uint32_t millis();
struct Port { void begin(long) {} bool available(); int read(); void print(const char*); void print(char); void print(long); void print(int v) { print((long)v); } void print(unsigned v) { print((long)v); } void println(const char*); void println(long); void println(int v) { println((long)v); } };
extern Port Serial;
