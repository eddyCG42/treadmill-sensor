#pragma once
#include <IPAddress.h>
class WiFiUDP : public Print {
 public:
  uint8_t begin(uint16_t) { return 1; }
  int parsePacket() { return 0; }
  int read(char*, size_t) { return 0; }
  IPAddress remoteIP() { return IPAddress(); }
  uint16_t remotePort() { return 0; }
  int beginPacket(IPAddress, uint16_t) { return 1; }
  int endPacket() { return 1; }
  size_t write(uint8_t) override { return 1; }
};
