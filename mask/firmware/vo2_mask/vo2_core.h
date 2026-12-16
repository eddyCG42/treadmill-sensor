// vo2_core.h — portable VO2 maths (no Arduino dependency, unit-tested on PC)
// ---------------------------------------------------------------------------
// Everything that turns raw sensor values into physiology lives here so it can
// be tested with synthetic data on a PC (see mask/test/). The ESP32 sketch only
// reads the sensors and feeds this module.
//
// Measurement model (expired-only flow, mixing chamber):
//   - Expired flow measured by a Venturi + SDP810 differential pressure.
//   - O2 (galvanic cell = O2 partial-pressure sensor) and CO2 (STC31) sampled in
//     the mixing chamber, so they are already volume-averaged over many breaths.
//   - Every second we store the STPD volume expired during that second and the
//     gas fractions; rolling windows (15 s / 30 s) give VE, FeO2, FeCO2 and the
//     Haldane transform gives VO2 / VCO2 / RER.
//
// Units used throughout: pressure hPa, temperature degC, RH %, flow L/s,
// volumes L, fractions 0..1 (dry gas), VO2/VCO2 mL/min STPD, VE L/min BTPS.
// ---------------------------------------------------------------------------
#pragma once
#include <stdint.h>

namespace vo2 {

constexpr double FIO2_DRY = 0.2093;    // dry atmospheric O2 fraction
constexpr double FICO2_DRY = 0.0004;   // dry atmospheric CO2 fraction (~400 ppm)
constexpr double P_STD_HPA = 1013.25;
constexpr double T_STD_K = 273.15;
constexpr double PH2O_37C_HPA = 62.7;  // saturated water vapour at 37 degC

// ---------- gas physics ----------
double satVaporPressureHpa(double tC);                       // Buck (1996)
double vaporPressureHpa(double tC, double rhPct);
double airDensity(double pHpa, double tC, double rhPct);     // kg/m3, humid air
// Multiply a volume measured at (P, T, RH) to get dry STPD volume.
double stpdFactor(double pHpa, double tC, double rhPct);
// Multiply an STPD volume to get BTPS (37 degC, saturated, ambient P).
double stpdToBtps(double pHpa);

// ---------- Venturi ----------
struct Venturi {
  double d1Mm = 30.0;   // inlet diameter
  double d2Mm = 19.0;   // throat diameter (19 mm: ~420 Pa at 7 L/s peak flow)
  double cd = 0.98;     // discharge coefficient (theoretical, refined by kCal)
  double kCal = 1.0;    // syringe calibration multiplier
  double deadbandPa = 0.15;  // dp below this reads as zero flow (sensor noise)
};
// Flow (L/s, at measured conditions) from Venturi differential pressure.
// dp <= 0 gives 0: the expiratory branch only ever flows one way.
double venturiFlowLps(double dpPa, double rho, const Venturi& v);
// Inverse, used by tests and the web page to show expected dp.
double venturiDpPa(double flowLps, double rho, const Venturi& v);

// ---------- O2 cell ----------
// A galvanic cell gives mV proportional to O2 partial pressure.
struct O2Cal {
  double mvPerHpa = 0.0;  // sensitivity; 0 = not calibrated
  double zeroMv = 0.0;    // offset (galvanic cells are ~0 mV in pure N2)
  bool valid() const { return mvPerHpa > 0; }
};
// Calibrate with the chamber full of ambient air.
O2Cal calibrateO2(double mvAir, double pHpa, double tC, double rhPct, double zeroMv = 0.0);
// Dry O2 fraction of the gas at (P, T, RH).
double o2FractionDry(double mv, const O2Cal& cal, double pHpa, double tC, double rhPct);

// ---------- CO2 ----------
// STC31 reports the CO2 fraction of the gas as sampled (wet). Convert to dry.
double co2FractionDry(double wetFraction, double pHpa, double tC, double rhPct);

// ---------- Haldane ----------
struct GasExchange {
  double vo2 = 0, vco2 = 0;  // mL/min STPD
  double rer = 0;
  double viStpd = 0;         // inspired volume L/min STPD
  bool ok = false;
};
// veStpd in L/min STPD, fractions dry.
GasExchange haldane(double veStpdLmin, double feo2, double feco2,
                    double fio2 = FIO2_DRY, double fico2 = FICO2_DRY);
// No CO2 sensor: estimate FeCO2 from an assumed RER.
GasExchange haldaneAssumedRer(double veStpdLmin, double feo2, double rer,
                              double fio2 = FIO2_DRY, double fico2 = FICO2_DRY);

// ---------- breath detection ----------
struct BreathConfig {
  double startLps = 0.12;   // flow above this starts an expiration (~7 L/min)
  double stopLps = 0.04;    // flow below this ...
  double stopHoldS = 0.08;  // ... for this long ends it
  double minDurS = 0.20;    // shorter events are rejected (cough, artefact)
  double minVolL = 0.08;    // smaller events are rejected
  double maxDurS = 8.0;     // longer = probably a leak or calibration flow
};
struct Breath {
  double tStart = 0, tEnd = 0;
  double volMeasL = 0;   // at measured conditions (used for syringe calibration)
  double volStpdL = 0;
  double peakLps = 0;
};
class BreathDetector {
 public:
  explicit BreathDetector(const BreathConfig& c = BreathConfig()) : cfg_(c) {}
  void setConfig(const BreathConfig& c) { cfg_ = c; }
  // Returns true when a valid breath just ended; read it with last().
  bool update(double tS, double flowLps, double dtS, double stpd);
  const Breath& last() const { return last_; }
  bool inBreath() const { return active_; }
  void reset() { active_ = false; waitQuiet_ = false; belowS_ = 0; }
  uint32_t rejected() const { return rejected_; }
 private:
  BreathConfig cfg_;
  bool active_ = false;
  bool waitQuiet_ = false;  // after an over-long event, wait for no flow
  double belowS_ = 0;
  Breath cur_, last_;
  uint32_t rejected_ = 0;
};

// ---------- per-second aggregation and rolling windows ----------
struct WindowResult {
  int seconds = 0;
  double veBtps = 0;     // L/min
  double veStpd = 0;     // L/min
  double rf = 0;         // breaths/min
  double vtBtps = 0;     // L
  double feo2 = 0, feco2 = 0;
  GasExchange gx;
  double veqO2 = 0, veqCO2 = 0;  // VE/VO2, VE/VCO2 (BTPS / STPD, classic)
  bool valid = false;
};

class Aggregator {
 public:
  static constexpr int N = 128;  // seconds of history kept
  // Gas readings lag the flow (tube transport + chamber + sensor response).
  // Volume of second n is paired with gas of second n + gasDelayS.
  void setGasDelay(int s) { delay_ = s < 0 ? 0 : (s > 30 ? 30 : s); }
  void setAssumedRer(double r) { assumedRer_ = r; }
  void setCo2Available(bool b) { co2_ = b; }
  // Call once per second.
  void pushSecond(double volStpdL, int breathsEnded, double feo2, double feco2, double pHpa);
  WindowResult window(int seconds) const;
  int count() const { return n_; }
  void reset() { n_ = 0; head_ = 0; }
 private:
  struct Rec { double vol; int breaths; double feo2, feco2, p; };
  Rec at(int ago) const { return r_[(head_ - 1 - ago + N) % N]; }
  Rec r_[N] = {};
  int head_ = 0, n_ = 0;
  int delay_ = 0;
  double assumedRer_ = 0.95;
  bool co2_ = true;
};

// Peak tracker: best rolling-window VO2 of a session.
struct PeakTracker {
  double vo2 = 0, vco2 = 0, rer = 0, ve = 0;
  double tS = 0;
  void reset() { *this = PeakTracker(); }
  void update(const WindowResult& w, double tS);
};

// ---------- flow calibration with a syringe ----------
// Collects breath volumes (measured conditions) from syringe strokes.
class SyringeCal {
 public:
  void start(double syringeL) { volL_ = syringeL; n_ = 0; }
  void add(double measuredL) { if (n_ < 32) v_[n_++] = measuredL; }
  int strokes() const { return n_; }
  // New kCal; returns false if not enough consistent strokes.
  // cvPct receives the coefficient of variation of the kept strokes.
  bool result(double oldK, double* newK, double* cvPct, int* kept) const;
 private:
  double volL_ = 3.0;
  double v_[32] = {};
  int n_ = 0;
};

// Expected VO2 (mL/kg/min) for treadmill running, ACSM equation.
// speed km/h, grade %.
double acsmRunningVo2(double speedKmh, double gradePct);

}  // namespace vo2
