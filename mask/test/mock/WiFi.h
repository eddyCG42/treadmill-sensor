#pragma once
#include <IPAddress.h>
enum { WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 };
enum { WL_CONNECTED = 3 };
struct WiFiClass {
  void persistent(bool) {}
  void setHostname(const char*) {}
  void mode(int) {}
  void begin(const char*, const char*) {}
  bool softAP(const char*, const char*) { return true; }
  IPAddress softAPIP() { return IPAddress(); }
  IPAddress localIP() { return IPAddress(); }
  int status() { return 0; }
};
extern WiFiClass WiFi;
