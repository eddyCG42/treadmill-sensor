// app.h — state shared between the sensor task, the main loop and the web page
#pragma once
#include <Arduino.h>
#include "sensors.h"
#include "settings.h"
#include "vo2_core.h"

enum Flag : uint32_t {
  F_O2_UNCAL = 1u << 0,   // O2 cell never calibrated: no VO2
  F_NO_CO2 = 1u << 1,     // no CO2 reading: VO2 uses the assumed RER
  F_DP_SAT = 1u << 2,     // SDP810 at full scale this second: flow clipped
  F_SDP_ERR = 1u << 3,    // flow sensor missing or I2C errors
  F_NO_BME = 1u << 4,     // no pressure: 1013 hPa assumed
  F_O2_RANGE = 1u << 5,   // FeO2 outside 10-21 %: leak or bad calibration
  F_NO_O2 = 1u << 6,      // ADS1115 missing
  F_CAL = 1u << 7,        // a calibration is running
};

struct Snapshot {
  uint32_t seq = 0, ms = 0;
  bool session = false;
  uint32_t sessionS = 0;
  vo2::WindowResult w30, w15;
  vo2::PeakTracker peak;
  EnvReadings env;
  double o2mv = 0, feo2Now = 0, feco2Now = 0;
  double flowLps = 0;      // last-second mean flow (measured conditions)
  uint32_t breaths = 0;    // total since boot
  int gasDelayS = 0;       // delay used to pair gas with flow
  int heaterPct = 0;       // anti-condensation heater duty
  int leak = -1;           // last seal test: -1 none, 0 leaking, 1 sealed
  char st[8] = "warmup";   // protocol v1 state
  char msg[64] = "";
  uint32_t flags = 0;
};

extern SemaphoreHandle_t gLiveMux;
extern Snapshot gLive;     // latest snapshot (copy under gLiveMux)

void snapshotJson(const Snapshot& s, String& out);
void flagsText(uint32_t flags, String& out);
// Executes one command line; the reply goes to `out`.
void processCommand(const String& line, Print& out);
// Sends a line to the Pi (USB serial) and, if Wi-Fi is up, by UDP.
void emitLine(const String& line);

// Print sink that collects text (for web / UDP replies).
class StrPrint : public Print {
 public:
  String s;
  size_t write(uint8_t c) override { s += (char)c; return 1; }
};
