#pragma once
#include <Arduino.h>
class Preferences {
 public:
  bool begin(const char*, bool) { return true; }
  void end() {}
  bool isKey(const char*) { return false; }
  double getDouble(const char*, double d) { return d; }
  int getInt(const char*, int d) { return d; }
  uint32_t getUInt(const char*, uint32_t d) { return d; }
  String getString(const char*, const String& d) { return d; }
  size_t putDouble(const char*, double) { return 8; }
  size_t putInt(const char*, int) { return 4; }
  size_t putUInt(const char*, uint32_t) { return 4; }
  size_t putString(const char*, const String&) { return 1; }
};
