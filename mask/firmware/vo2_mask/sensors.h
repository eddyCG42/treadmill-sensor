// sensors.h — I2C sensor drivers (all called from the sensor task only)
#pragma once
#include <Arduino.h>

struct EnvReadings {
  // BME280 (absolute pressure; T/RH fallback for the chamber gas)
  bool bmeOk = false;
  double pHpa = 1013.25, bmeT = 22.0, bmeRh = 50.0;
  // SHT40 (or SHTC3) on the sensor PCB, in the mixing chamber
  bool shtOk = false;
  double shtT = 0, shtRh = 0;
  // STC31-C
  bool co2Ok = false;
  double co2WetPct = 0, stcT = 0;
  uint32_t co2Count = 0;
  // Gas temperature / humidity used for corrections (chamber)
  double gasT() const { return shtOk ? shtT : bmeT; }
  double gasRh() const { return shtOk ? shtRh : bmeRh; }
};

struct SensorPresence {
  bool sdp = false, ads = false, bme = false, sht = false, stc = false;
};

class Sensors {
 public:
  void begin(bool co2Enabled);
  const SensorPresence& present() const { return have_; }

  // SDP810 differential pressure (Pa). False on CRC/I2C error.
  bool readDp(double* dpPa, double* tC);
  uint32_t dpErrors() const { return dpErr_; }

  // ADS1115 differential A0-A1, millivolts. False on error.
  bool readO2mV(double* mv);

  // Non-blocking environment cycle: call often, it advances a small state
  // machine (BME280 read, SHT40 trigger/read, STC31 compensation/trigger/read).
  void pollEnv(uint32_t nowMs);
  // Direct BME280 pressure read (leak test, 10 Hz). False if no BME280.
  bool readPressureNow(double* hPa);
  const EnvReadings& env() const { return env_; }

  // Retry missing sensors (hot-plug of the chamber cable).
  void rescan(bool co2Enabled);

 private:
  bool startSdp();
  bool i2cCmd(uint8_t addr, uint16_t cmd);
  bool i2cCmdArg(uint8_t addr, uint16_t cmd, uint16_t arg);
  int i2cReadWords(uint8_t addr, uint16_t* words, int n);  // CRC-checked
  bool startStc();
  SensorPresence have_;
  EnvReadings env_;
  uint32_t dpErr_ = 0;
  int envState_ = 0;
  uint32_t envT0_ = 0, stcT0_ = 0, shtT0_ = 0;
  bool stcPending_ = false, shtPending_ = false;
  bool sht40_ = true;  // false = SHTC3 at 0x70
};

uint8_t sensirionCrc8(const uint8_t* data, int len);
