// net.h — optional Wi-Fi: UDP to the Pi + standalone web page for the iPad
#pragma once
#include <Arduino.h>

void netBegin();
// lastPiContactMs: last time the Pi talked over USB serial (wifi=2 "auto"
// starts Wi-Fi only when the Pi has been silent for 60 s).
void netLoop(uint32_t lastPiContactMs);
void netSend(const String& line);   // UDP copy of a JSON line, if connected
String netInfo();                   // one-line Wi-Fi status
