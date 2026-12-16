#pragma once
#include <Arduino.h>
class IPAddress {
 public:
  IPAddress() {}
  IPAddress(uint32_t) {}
  IPAddress(uint8_t, uint8_t, uint8_t, uint8_t) {}
  bool fromString(const String&) { return false; }
  String toString() const { return "0.0.0.0"; }
  bool operator!=(const IPAddress&) const { return false; }
};
