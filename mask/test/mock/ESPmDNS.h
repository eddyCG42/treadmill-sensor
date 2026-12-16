#pragma once
#include <IPAddress.h>
struct MDNSResponder {
  bool begin(const char*) { return true; }
  bool addService(const char*, const char*, uint16_t) { return true; }
  IPAddress queryHost(const String&, uint32_t) { return IPAddress(); }
};
extern MDNSResponder MDNS;
