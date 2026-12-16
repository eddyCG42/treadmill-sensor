// logstore.h — per-session CSV files on the ESP32 flash (LittleFS)
#pragma once
#include <Arduino.h>

bool logBegin();
// Opens a new session file; `epoch` (from the Pi's `time` command) may be 0.
bool logStart(uint32_t epoch, String& nameOut);
void logRow(const String& csvLine);
void logStop();
bool logActive();
String logCurrent();
void logListJson(String& out);   // [{"name":..,"size":..},...]
bool logRemove(const String& name);
size_t logFreeBytes();
// Path for a file name, or "" if the name is not a session file.
String logPath(const String& name);
