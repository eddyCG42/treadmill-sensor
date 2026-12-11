// Host unit tests for vo2_core (no Arduino). Run: make -C mask/test
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../firmware/vo2_mask/vo2_core.h"

using namespace vo2;

static int fails = 0, checks = 0;
#define NEAR(a, b, tol, what)                                                  \
  do {                                                                         \
    checks++;                                                                  \
    double _a = (a), _b = (b);                                                 \
    if (fabs(_a - _b) > (tol)) {                                               \
      fails++;                                                                 \
      printf("FAIL %s: got %.6g expected %.6g (tol %.3g)\n", what, _a, _b,     \
             (double)(tol));                                                   \
    }                                                                          \
  } while (0)
#define TRUE(c, what)                                                          \
  do {                                                                         \
    checks++;                                                                  \
    if (!(c)) { fails++; printf("FAIL %s\n", what); }                          \
  } while (0)

// Deterministic noise
static double noise(double amp) {
  return amp * (2.0 * rand() / (double)RAND_MAX - 1.0);
}

static void testPhysics() {
  NEAR(satVaporPressureHpa(20), 23.39, 0.05, "psat 20C");
  NEAR(satVaporPressureHpa(37), 62.8, 0.2, "psat 37C");
  NEAR(airDensity(1013.25, 20, 0), 1.2041, 0.002, "rho dry 20C");
  NEAR(stpdFactor(1013.25, 0, 0), 1.0, 1e-9, "stpd at std");
  NEAR(stpdToBtps(1013.25), 1.2104, 0.002, "stpd->btps sea level");
  Venturi v;
  v.deadbandPa = 0;
  double rho = airDensity(1000, 30, 90);
  for (double q : {0.05, 0.5, 2.0, 3.33}) {
    NEAR(venturiFlowLps(venturiDpPa(q, rho, v), rho, v), q, 1e-9, "venturi round trip");
  }
  TRUE(venturiFlowLps(-5, rho, v) == 0, "venturi negative dp -> 0");
  // Peak expiratory flow at max effort is ~7 L/s (420 L/min), far above VE:
  // it must stay inside the SDP810-500Pa range.
  double dpMax = venturiDpPa(7.0, rho, v);
  printf("  info: venturi %.0f/%.0f mm -> dp %.0f Pa at 7 L/s peak, %.2f Pa at 10 L/min\n",
         v.d1Mm, v.d2Mm, dpMax, venturiDpPa(10.0 / 60.0, rho, v));
  TRUE(dpMax < 480, "dp at 7 L/s < 480 Pa");
}

static void testO2Cal() {
  // Cell: 10 mV in air at 1013 hPa, 50 % RH, 22 degC
  O2Cal c = calibrateO2(10.0, 1013, 22, 50);
  NEAR(o2FractionDry(10.0, c, 1013, 22, 50), FIO2_DRY, 1e-9, "O2 cal returns FiO2");
  // Same air, different pressure: cell output scales with pressure, fraction does not
  double mv = 10.0 * (980 - vaporPressureHpa(22, 50)) / (1013 - vaporPressureHpa(22, 50));
  NEAR(o2FractionDry(mv, c, 980, 22, 50), FIO2_DRY, 1e-9, "O2 pressure compensation");
  // Expired gas 16 % dry, saturated at 32 degC
  double pp = 0.16 * (1000 - vaporPressureHpa(32, 100));
  NEAR(o2FractionDry(pp * c.mvPerHpa, c, 1000, 32, 100), 0.16, 1e-9, "O2 wet -> dry");
}

static void testHaldane() {
  // VE 80 L/min STPD, VO2 3.2 L/min, VCO2 3.0 L/min
  double ve = 80, vo2 = 3.2, vco2 = 3.0;
  double vi = ve + vo2 - vco2;
  double feco2 = (vco2 + vi * FICO2_DRY) / ve;
  double feo2 = (vi * FIO2_DRY - vo2) / ve;
  GasExchange g = haldane(ve, feo2, feco2);
  NEAR(g.vo2, 3200, 1e-6, "haldane vo2");
  NEAR(g.vco2, 3000, 1e-6, "haldane vco2");
  NEAR(g.rer, 3.0 / 3.2, 1e-9, "haldane rer");
  GasExchange a = haldaneAssumedRer(ve, feo2, 3.0 / 3.2);
  NEAR(a.vo2, 3200, 0.01, "assumed rer exact");
  GasExchange b = haldaneAssumedRer(ve, feo2, 0.95);
  printf("  info: RER assumed 0.95 vs true 0.94 -> VO2 error %.2f %%\n", 100 * (b.vo2 / 3200 - 1));
  NEAR(b.vo2, 3200, 3200 * 0.02, "assumed rer 0.95 within 2 %");
}

// Full chain: breaths -> venturi dp (+ noise) -> flow -> detector/aggregator.
static void testChain(double veBtps, double vo2Lmin, double vco2Lmin, double rf,
                      int delayS, bool withCo2) {
  const double P = 1000, T = 31, RH = 95;  // chamber conditions
  const double dt = 0.01;
  double veStpd = veBtps / stpdToBtps(P);
  double vi = veStpd + vo2Lmin - vco2Lmin;
  double feco2 = (vco2Lmin + vi * FICO2_DRY) / veStpd;
  double feo2 = (vi * FIO2_DRY - vo2Lmin) / veStpd;
  double stpd = stpdFactor(P, T, RH);
  double veMeas = veStpd / stpd;                 // L/min at chamber conditions
  double vtMeas = veMeas / rf;
  double period = 60.0 / rf, te = 0.55 * period;
  double peak = vtMeas * 3.14159265 / (2 * te);  // half-sine area = vt

  Venturi v;
  double rho = airDensity(P, T, RH);
  O2Cal cal = calibrateO2(11.0, P, 22, 40);
  double pv = vaporPressureHpa(T, RH);
  double o2mv = feo2 * (P - pv) * cal.mvPerHpa;   // what the cell outputs
  double co2wet = feco2 * (P - pv) / P;           // what the STC31 outputs

  BreathDetector det;
  Aggregator agg;
  agg.setGasDelay(delayS);
  agg.setCo2Available(withCo2);
  agg.setAssumedRer(0.95);
  double volSec = 0;
  int breathsSec = 0, breaths = 0, satCount = 0;
  double vtSum = 0;
  srand(42);
  const double dur = 120;
  for (int i = 1; i <= (int)(dur / dt); ++i) {
    double t = i * dt;
    double ph = fmod(t, period);
    double q = ph < te ? peak * sin(3.14159265 * ph / te) : 0.0;
    double dp = venturiDpPa(q, rho, v) + noise(0.05);  // SDP810 noise
    if (dp > 500) dp = 500, satCount++;                 // sensor range
    double f = venturiFlowLps(dp, rho, v);
    volSec += f * dt * stpd;
    if (det.update(t, f, dt, stpd)) { breathsSec++; breaths++; vtSum += det.last().volStpdL; }
    if (i % 100 == 0) {
      double fo2 = o2FractionDry(o2mv + noise(0.005), cal, P, T, RH);
      double fco2 = co2FractionDry(co2wet + noise(0.0005), P, T, RH);
      agg.pushSecond(volSec, breathsSec, fo2, fco2, P);
      volSec = 0;
      breathsSec = 0;
    }
  }
  WindowResult w = agg.window(30);
  char name[96];
  snprintf(name, sizeof name, "chain VE%.0f RF%.0f co2=%d", veBtps, rf, withCo2);
  printf("  info: %s -> VO2 %.0f (true %.0f) VCO2 %.0f RER %.3f VE %.1f RF %.1f VT %.2f\n",
         name, w.gx.vo2, vo2Lmin * 1000, w.gx.vco2, w.gx.rer, w.veBtps, w.rf, w.vtBtps);
  printf("        peak flow %.2f L/s, peak dp %.0f Pa, saturated samples %d\n", peak,
         venturiDpPa(peak, rho, v), satCount);
  TRUE(w.valid, name);
  TRUE(satCount == 0, "no dp saturation");
  NEAR(w.veBtps, veBtps, veBtps * 0.01, "chain VE within 1 %");
  NEAR(w.gx.vo2, vo2Lmin * 1000, vo2Lmin * 1000 * (withCo2 ? 0.015 : 0.04), "chain VO2");
  NEAR(w.rf, rf, 2.5, "chain RF");
  NEAR(breaths, dur / period, 2, "breath count");
}

static void testSyringe() {
  SyringeCal s;
  s.start(3.0);
  double meas[] = {2.80, 2.82, 2.79, 2.81, 3.40 /* outlier */, 2.80};
  for (double m : meas) s.add(m);
  double k, cv;
  int kept;
  TRUE(s.result(1.0, &k, &cv, &kept), "syringe result ok");
  TRUE(kept == 5, "syringe outlier rejected");
  NEAR(k, 3.0 / 2.804, 1e-3, "syringe k");
  SyringeCal s2;
  s2.start(3.0);
  s2.add(2.8);
  TRUE(!s2.result(1.0, &k, &cv, &kept), "syringe needs >= 3 strokes");
}

static void testBreathRejects() {
  BreathDetector d;
  int n = 0;
  // 0.1 s blip: too short
  for (int i = 0; i < 100; ++i) n += d.update(i * 0.01, i < 10 ? 0.5 : 0, 0.01, 1);
  TRUE(n == 0 && d.rejected() == 1, "short blip rejected");
  // continuous 10 s flow (leak/calibration): rejected
  BreathDetector d2;
  for (int i = 0; i < 1100; ++i) n += d2.update(i * 0.01, i < 1000 ? 0.5 : 0, 0.01, 1);
  TRUE(n == 0, "continuous flow is not a breath");
}

static void testAcsm() {
  NEAR(acsmRunningVo2(12, 1), 0.2 * 200 + 0.9 * 200 * 0.01 + 3.5, 1e-9, "acsm");
}

int main() {
  testPhysics();
  testO2Cal();
  testHaldane();
  testChain(25, 1.0, 0.85, 18, 0, true);    // easy jog
  testChain(90, 3.6, 3.6, 40, 6, true);     // hard, with gas delay
  testChain(150, 4.4, 4.9, 58, 8, true);    // max effort
  testChain(90, 3.6, 3.42, 40, 6, false);   // no CO2, true RER 0.95
  testSyringe();
  testBreathRejects();
  testAcsm();
  printf("%d/%d checks passed\n", checks - fails, checks);
  return fails ? 1 : 0;
}
