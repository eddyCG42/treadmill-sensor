#pragma once
#include <Wire.h>
enum adsGain_t { GAIN_SIXTEEN = 0x0A00 };
#define RATE_ADS1115_128SPS 0x0080
#define ADS1X15_REG_CONFIG_MUX_DIFF_0_1 0x0000
class Adafruit_ADS1115 {
 public:
  bool begin(uint8_t, TwoWire*) { return true; }
  void setGain(adsGain_t) {}
  void setDataRate(uint16_t) {}
  void startADCReading(uint16_t, bool) {}
  int16_t getLastConversionResults() { return 0; }
  float computeVolts(int16_t) { return 0; }
};
