#pragma once
#include <Arduino.h>
class File : public Print {
 public:
  explicit operator bool() const { return false; }
  size_t write(uint8_t) override { return 1; }
  void flush() {}
  void close() {}
  const char* name() const { return ""; }
  size_t size() const { return 0; }
  File openNextFile() { return File(); }
};
