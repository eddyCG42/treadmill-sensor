// sensors.cpp — SDP810, ADS1115, BME280, SHT40 (or SHTC3), STC31-C
#include "sensors.h"
#include <Wire.h>
#include <Adafruit_ADS1X15.h>
#include <Adafruit_BME280.h>
#include "config.h"

static Adafruit_ADS1115 ads;
static Adafruit_BME280 bme;

// Sensirion CRC-8: poly 0x31, init 0xFF (CRC(0xBEEF) = 0x92)
uint8_t sensirionCrc8(const uint8_t* data, int len) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : (crc << 1);
  }
  return crc;
}

bool Sensors::i2cCmd(uint8_t addr, uint16_t cmd) {
  Wire.beginTransmission(addr);
  Wire.write(cmd >> 8);
  Wire.write(cmd & 0xFF);
  return Wire.endTransmission() == 0;
}

bool Sensors::i2cCmdArg(uint8_t addr, uint16_t cmd, uint16_t arg) {
  uint8_t a[2] = {(uint8_t)(arg >> 8), (uint8_t)(arg & 0xFF)};
  Wire.beginTransmission(addr);
  Wire.write(cmd >> 8);
  Wire.write(cmd & 0xFF);
  Wire.write(a[0]);
  Wire.write(a[1]);
  Wire.write(sensirionCrc8(a, 2));
  return Wire.endTransmission() == 0;
}

int Sensors::i2cReadWords(uint8_t addr, uint16_t* words, int n) {
  int want = n * 3;
  if (Wire.requestFrom((int)addr, want) != want) {
    while (Wire.available()) Wire.read();
    return -1;
  }
  for (int i = 0; i < n; ++i) {
    uint8_t b[3];
    for (int j = 0; j < 3; ++j) b[j] = Wire.read();
    if (sensirionCrc8(b, 2) != b[2]) return -2;
    words[i] = ((uint16_t)b[0] << 8) | b[1];
  }
  return n;
}

// ---------------- SDP810 ----------------
bool Sensors::startSdp() {
  i2cCmd(ADDR_SDP810, 0x3FF9);  // stop, in case it was running
  delay(2);
  // Continuous, differential-pressure temperature compensation, average till read
  if (!i2cCmd(ADDR_SDP810, 0x3615)) return false;
  delay(25);
  return true;
}

bool Sensors::readDp(double* dpPa, double* tC) {
  if (!have_.sdp) return false;
  uint16_t w[3];
  if (i2cReadWords(ADDR_SDP810, w, 3) != 3) {
    dpErr_++;
    return false;
  }
  int16_t raw = (int16_t)w[0];
  int16_t rawT = (int16_t)w[1];
  uint16_t scale = w[2] ? w[2] : 60;  // 60 / Pa for the -500Pa version
  *dpPa = (double)raw / scale;
  if (tC) *tC = rawT / 200.0;
  return true;
}

// ---------------- ADS1115 (O2 cell) ----------------
bool Sensors::readO2mV(double* mv) {
  if (!have_.ads) return false;
  int16_t raw = ads.getLastConversionResults();
  *mv = ads.computeVolts(raw) * 1000.0;
  return true;
}

// ---------------- STC31-C ----------------
bool Sensors::startStc() {
  // CO2 in air, 0-40 vol%, low-cross-sensitivity mode (0x0013)
  return i2cCmdArg(ADDR_STC31, 0x3615, 0x0013);
}

void Sensors::begin(bool co2Enabled) {
  Wire.begin(PIN_SDA, PIN_SCL, I2C_HZ);
  Wire.setTimeOut(20);
  rescan(co2Enabled);
}

void Sensors::rescan(bool co2Enabled) {
  if (!have_.sdp) have_.sdp = startSdp();
  if (!have_.ads) {
    have_.ads = ads.begin(ADDR_ADS1115, &Wire);
    if (have_.ads) {
      ads.setGain(GAIN_SIXTEEN);  // +/-0.256 V, 7.8 uV/LSB: cell gives 7-13 mV
      ads.setDataRate(RATE_ADS1115_128SPS);
      ads.startADCReading(ADS1X15_REG_CONFIG_MUX_DIFF_0_1, /*continuous=*/true);
    }
  }
  if (!have_.bme) {
    have_.bme = bme.begin(ADDR_BME280, &Wire) || bme.begin(0x77, &Wire);
    if (have_.bme)
      bme.setSampling(Adafruit_BME280::MODE_NORMAL, Adafruit_BME280::SAMPLING_X2,
                      Adafruit_BME280::SAMPLING_X16, Adafruit_BME280::SAMPLING_X1,
                      Adafruit_BME280::FILTER_X4, Adafruit_BME280::STANDBY_MS_125);
  }
  if (!have_.sht) {
    Wire.beginTransmission(ADDR_SHT40);
    if (Wire.endTransmission() == 0) {
      have_.sht = true;
      sht40_ = true;
    } else if (i2cCmd(ADDR_SHTC3, 0x3517)) {  // SHTC3 wake-up answers if present
      have_.sht = true;
      sht40_ = false;
      delayMicroseconds(300);
      i2cCmd(ADDR_SHTC3, 0xB098);
    }
  }
  if (co2Enabled && !have_.stc) have_.stc = startStc();
  if (!co2Enabled) have_.stc = false;
}

bool Sensors::readPressureNow(double* hPa) {
  if (!have_.bme) return false;
  double p = bme.readPressure() / 100.0;
  if (!(p > 500 && p < 1200)) return false;
  *hPa = p;
  return true;
}

void Sensors::pollEnv(uint32_t now) {
  // Finish pending conversions
  if (shtPending_ && now - shtT0_ >= SHT_MEAS_MS) {
    shtPending_ = false;
    uint16_t w[2];
    if (i2cReadWords(sht40_ ? ADDR_SHT40 : ADDR_SHTC3, w, 2) == 2) {
      if (sht40_) {
        env_.shtT = -45.0 + 175.0 * w[0] / 65535.0;
        env_.shtRh = constrain(-6.0 + 125.0 * w[1] / 65535.0, 0.0, 100.0);
      } else {
        env_.shtT = -45.0 + 175.0 * w[0] / 65536.0;
        env_.shtRh = 100.0 * w[1] / 65536.0;
      }
      env_.shtOk = true;
    } else {
      env_.shtOk = false;
    }
    if (!sht40_) i2cCmd(ADDR_SHTC3, 0xB098);  // SHTC3 sleep
  }
  if (stcPending_ && now - stcT0_ >= STC31_MEAS_MS) {
    stcPending_ = false;
    uint16_t w[2];
    if (i2cReadWords(ADDR_STC31, w, 2) == 2) {
      env_.co2WetPct = ((double)w[0] - 16384.0) / 32768.0 * 100.0;
      env_.stcT = (int16_t)w[1] / 200.0;
      env_.co2Ok = true;
      env_.co2Count++;
    } else {
      env_.co2Ok = false;
    }
  }
  if (now - envT0_ < ENV_PERIOD_MS) return;
  envT0_ = now;

  if (have_.bme) {
    double p = bme.readPressure() / 100.0;
    double t = bme.readTemperature();
    double h = bme.readHumidity();
    env_.bmeOk = p > 500 && p < 1200 && !isnan(t) && !isnan(h);
    if (env_.bmeOk) { env_.pHpa = p; env_.bmeT = t; env_.bmeRh = h; }
  }
  if (have_.sht && !shtPending_) {
    bool ok;
    if (sht40_) {
      Wire.beginTransmission(ADDR_SHT40);
      Wire.write(0xFD);  // measure T and RH, high precision
      ok = Wire.endTransmission() == 0;
    } else {
      i2cCmd(ADDR_SHTC3, 0x3517);
      delayMicroseconds(300);
      ok = i2cCmd(ADDR_SHTC3, 0x7866);
    }
    if (ok) { shtPending_ = true; shtT0_ = now; }
  }
  if (have_.stc && !stcPending_) {
    // Feed humidity, temperature and pressure compensation, then measure.
    double rh = env_.gasRh(), t = env_.gasT();
    i2cCmdArg(ADDR_STC31, 0x3624, (uint16_t)constrain(rh * 65535.0 / 100.0, 0.0, 65535.0));
    i2cCmdArg(ADDR_STC31, 0x361E, (uint16_t)(int16_t)lround(t * 200.0));
    i2cCmdArg(ADDR_STC31, 0x362F, (uint16_t)lround(env_.pHpa));
    if (i2cCmd(ADDR_STC31, 0x3639)) { stcPending_ = true; stcT0_ = now; }
  }
}
