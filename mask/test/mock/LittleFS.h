#pragma once
#include <FS.h>
class LittleFSFS {
 public:
  bool begin(bool) { return true; }
  size_t totalBytes() { return 1500000; }
  size_t usedBytes() { return 0; }
  File open(const String&, const char* = "r") { return File(); }
  bool remove(const String&) { return true; }
};
extern LittleFSFS LittleFS;
