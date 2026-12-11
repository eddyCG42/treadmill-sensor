#pragma once
#include <Arduino.h>
class TwoWire : public Stream {
 public:
  bool begin(int, int, uint32_t) { return true; }
  void setTimeOut(uint16_t) {}
  void beginTransmission(uint8_t) {}
  uint8_t endTransmission() { return 0; }
  size_t write(uint8_t) override { return 1; }
  uint8_t requestFrom(int, int n) { return (uint8_t)n; }
};
extern TwoWire Wire;
