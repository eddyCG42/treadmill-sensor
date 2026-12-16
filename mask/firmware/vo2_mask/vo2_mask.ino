// VO2 mask — XIAO ESP32-S3 firmware
// ---------------------------------------------------------------------------
// Reads the expired-air flow (Venturi + SDP810), O2 (galvanic cell via
// ADS1115), CO2 (STC31-C + SHT40) and pressure (BME280) in the mixing chamber,
// detects breaths and computes VE, VO2, VCO2 and RER every second.
//
// Link to EddyPi: USB serial (primary). One JSON object per line:
//   {"type":"vo2",...}     every second (see mask/PROTOCOL.md)
//   {"type":"breath",...}  at the end of each expiration
//   {"type":"cal",...}     calibration results
//   {"type":"session",...} recording start / stop
// Plain-text lines ([OK], [ERR], [CONFIG], $HELLO) answer commands, like the
// Feather firmware. Commands are text lines: `help` lists them.
//
// Optional Wi-Fi (setting `wifi`): same JSON by UDP to the Pi, plus a web page
// served by the mask itself so the iPad works when the Pi is off.
// Every session is also written to the ESP32 flash (LittleFS CSV).
//
// Threads: sensorTask (core 1, 100 Hz) owns the I2C bus and the maths;
// loop() owns serial, Wi-Fi, the web server and the flash logs.
// ---------------------------------------------------------------------------
#include <Arduino.h>
#include "app.h"
#include "config.h"
#include "logstore.h"
#include "net.h"
#include "sensors.h"
#include "settings.h"
#include "vo2_core.h"

// ---------------- shared state ----------------
SemaphoreHandle_t gLiveMux;
Snapshot gLive;

static Sensors sensors;
static vo2::BreathDetector det;
static vo2::Aggregator agg;
static vo2::PeakTracker peak;
static vo2::SyringeCal syringe;
static SemaphoreHandle_t coreMux;   // guards the objects above + calibration
static QueueHandle_t snapQ;         // Snapshot, sensor task -> loop
static QueueHandle_t eventQ;        // EventMsg, sensor task -> loop

struct EventMsg { char text[240]; };

enum CalMode { CAL_NONE, CAL_ZERO, CAL_O2, CAL_CO2, CAL_FLOW, CAL_LEAK };
static CalMode calMode = CAL_NONE;
static bool calAuto = false;        // automatic (boot) calibration: quieter, stricter
static uint32_t calT0 = 0;
static double calSum = 0, calSum2 = 0, calP = 0, calT = 0, calRh = 0, calRef = 0;
static int calN = 0;
static bool calBreathSeen = false;
static double flowSyringeL = 3.0;

// Leak test (positive pressure, chamber outlet capped): see leakStep()
enum LeakPhase { LK_BASE, LK_WAIT_RISE, LK_RISING, LK_HOLD };
static LeakPhase leakPhase = LK_BASE;
static double lkP0 = 0, lkP1 = 0, lkMax = 0;
static uint32_t lkT = 0;
static int lastLeakResult = -1;     // -1 never tested, 0 leaking, 1 sealed

static volatile bool saveRequested = false;
static volatile bool peakResetRequested = false;

// Session (loop side)
static bool sessionOn = false;
static uint32_t sessionStartMs = 0, lastBreathMs = 0, epochAtBoot = 0;
static uint32_t recentBreaths[32];  // ms of recent breath ends (ring)
static int recentHead = 0;
static uint32_t lastPiContactMs = 0;

static void heaterBegin();
static void heaterWrite(int pct);

// ---------------- helpers ----------------
// Auxiliary messages (breath, cal, session, mark) are sent as `EV {json}` so a
// protocol-v1 reader, which only parses lines starting with '{', skips them.
static void pushEvent(const char* fmt, ...) {
  EventMsg m;
  va_list ap;
  va_start(ap, fmt);
  strcpy(m.text, "EV ");
  vsnprintf(m.text + 3, sizeof m.text - 3, fmt, ap);
  va_end(ap);
  xQueueSend(eventQ, &m, 0);
}

static vo2::Venturi venturiFromSettings() {
  vo2::Venturi v;
  v.d1Mm = S.d1Mm;
  v.d2Mm = S.d2Mm;
  v.cd = S.cd;
  v.kCal = S.kCal;
  v.deadbandPa = S.deadbandPa;
  return v;
}

static void applyCoreSettings() {
  vo2::BreathConfig bc;
  bc.startLps = S.brStartLps;
  bc.stopLps = S.brStopLps;
  det.setConfig(bc);
  if (S.gasDelayS >= 0) agg.setGasDelay(S.gasDelayS);
  agg.setAssumedRer(S.assumedRer);
}

// Auto gas delay from the measured ventilation (L/s at chamber conditions).
static int autoGasDelay(double flowMeanLps) {
  if (flowMeanLps < 0.05) flowMeanLps = 0.05;
  double d = S.gasLagS + S.chamberL / flowMeanLps;
  return d > 30 ? 30 : (int)lround(d);
}

static void calFinish(bool ok, const char* what, const char* msg) {
  pushEvent("{\"type\":\"cal\",\"what\":\"%s\",\"ok\":%s,\"auto\":%s,\"msg\":\"%s\"}", what,
            ok ? "true" : "false", calAuto ? "true" : "false", msg);
  calMode = CAL_NONE;
  calAuto = false;
}

static void calBegin(CalMode m, bool automatic, double ref = 0) {
  calMode = m;
  calAuto = automatic;
  calT0 = millis();
  calSum = calSum2 = calP = calT = calRh = 0;
  calN = 0;
  calRef = ref;
  calBreathSeen = false;
  leakPhase = LK_BASE;
  lkP0 = lkP1 = lkMax = 0;
  lkT = calT0;
}

// Positive-pressure seal check, called at 10 Hz with the chamber pressure.
// The user caps the chamber outlet, breathes out gently until the mask
// pressurises (> 1.5 hPa), then holds the breath with the glottis closed.
// Mask + tube + chamber are then a closed volume: the pressure must hold.
static void leakStep(uint32_t now, double p) {
  char msg[120];
  uint32_t el = now - calT0;
  switch (leakPhase) {
    case LK_BASE:
      calSum += p;
      calN++;
      if (el >= 1000) { lkP0 = calSum / calN; leakPhase = LK_WAIT_RISE; }
      return;
    case LK_WAIT_RISE:
      if (p - lkP0 > 1.5) { leakPhase = LK_RISING; lkT = now; lkMax = p; return; }
      if (el > 20000) {
        lastLeakResult = -1;
        calFinish(false, "leak", "no pressure rise: cap the chamber outlet, then breathe out gently");
      }
      return;
    case LK_RISING:  // wait until the pressure stops climbing (breath held)
      if (p > lkMax) { lkMax = p; lkT = now; }
      if (now - lkT >= 700) { lkP1 = p; lkT = now; leakPhase = LK_HOLD; }
      if (el > 30000) calFinish(false, "leak", "pressure kept rising: stop pushing and hold the breath");
      return;
    case LK_HOLD:
      if (now - lkT < 3000) return;
      double hold = (p - lkP0) / (lkP1 - lkP0);
      bool sealed = hold >= 0.75;
      lastLeakResult = sealed ? 1 : 0;
      snprintf(msg, sizeof msg, "%s: %.1f hPa held at %.0f %% after 3 s", sealed ? "sealed" : "LEAK",
               lkP1 - lkP0, 100.0 * hold);
      calFinish(sealed, "leak", msg);
      return;
  }
}

// Per-second calibration steps (sensor task, coreMux held)
static void calStepSecond(uint32_t now, double o2mv, bool o2ok, const EnvReadings& env,
                          bool co2ok, double co2DryNoOffset) {
  char msg[160];
  uint32_t el = now - calT0;
  if (calMode == CAL_O2) {
    if (o2ok) { calSum += o2mv; calP += env.pHpa; calT += env.gasT(); calRh += env.gasRh(); calN++; }
    if (el < 10000) return;
    if (calBreathSeen) return calFinish(false, "o2", "breathing detected: take the mask off and flush the chamber");
    if (calN < 8) return calFinish(false, "o2", "no O2 reading (ADS1115?)");
    double mv = calSum / calN, p = calP / calN, t = calT / calN, rh = calRh / calN;
    if (mv < O2_MV_MIN_AIR || mv > O2_MV_MAX_AIR) {
      snprintf(msg, sizeof msg, "cell gives %.2f mV in air (expected 7-13): check wiring or replace cell", mv);
      return calFinish(false, "o2", msg);
    }
    vo2::O2Cal c = vo2::calibrateO2(mv, p, t, rh, S.o2ZeroMv);
    if (calAuto && S.o2MvPerHpa > 0 && fabs(c.mvPerHpa / S.o2MvPerHpa - 1.0) > 0.08) {
      snprintf(msg, sizeof msg, "skipped: %.1f %% away from last calibration (chamber not flushed?)",
               100.0 * (c.mvPerHpa / S.o2MvPerHpa - 1.0));
      return calFinish(false, "o2", msg);
    }
    S.o2MvPerHpa = c.mvPerHpa;
    saveRequested = true;
    snprintf(msg, sizeof msg, "%.3f mV in air at %.1f hPa, k=%.6f mV/hPa", mv, p, c.mvPerHpa);
    return calFinish(true, "o2", msg);
  }
  if (calMode == CAL_CO2) {
    if (co2ok) { calSum += co2DryNoOffset * 100.0; calN++; }
    if (el < 15000) return;
    if (calBreathSeen) return calFinish(false, "co2", "breathing detected: use outdoor or well-ventilated air");
    if (calN < 8) return calFinish(false, "co2", "no CO2 reading (STC31?)");
    double off = calRef - calSum / calN;
    if (calAuto && fabs(off - S.co2OffsetPct) > 0.3) {
      snprintf(msg, sizeof msg, "skipped: %.2f %% CO2 read, chamber not at ambient air?", calSum / calN);
      return calFinish(false, "co2", msg);
    }
    if (fabs(off) > 1.0) {
      snprintf(msg, sizeof msg, "offset %.2f %% too large: sensor or wiring problem", off);
      return calFinish(false, "co2", msg);
    }
    S.co2OffsetPct = off;
    saveRequested = true;
    snprintf(msg, sizeof msg, "read %.3f %%, reference %.3f %%, offset %.3f %%", calSum / calN, calRef, off);
    return calFinish(true, "co2", msg);
  }
  if (calMode == CAL_LEAK && !sensors.present().bme) {
    return calFinish(false, "leak", "no BME280: leak test needs the chamber pressure");
  }
  if (calMode == CAL_FLOW && el > 300000) {
    return calFinish(false, "flow", "timeout (5 min): send `cal flow end` after the strokes");
  }
}

// Protocol v1 state: warmup | cal | ok | leak | err, with a short French text.
static void setStatus(Snapshot& s, uint32_t now, bool o2cal, bool o2ok, bool dpErr) {
  const char* st = "ok";
  const char* msg = "";
  char buf[64];
  if (calMode != CAL_NONE) {
    st = "cal";
    switch (calMode) {
      case CAL_ZERO: msg = "Zéro débit : air immobile"; break;
      case CAL_O2: msg = "Calibration O2 à l'air ambiant"; break;
      case CAL_CO2: msg = "Calibration CO2 à l'air extérieur"; break;
      case CAL_FLOW:
        snprintf(buf, sizeof buf, "Seringue : %d coups", syringe.strokes());
        msg = buf;
        break;
      case CAL_LEAK:
        msg = leakPhase <= LK_WAIT_RISE ? "Bouche la sortie, souffle doucement"
                                        : "Retiens ta respiration 3 s";
        break;
      default: break;
    }
  } else if (!sensors.present().sdp || dpErr) {
    st = "err"; msg = "Capteur de débit absent";
  } else if (!o2ok) {
    st = "err"; msg = "Cellule O2 absente";
  } else if (!o2cal) {
    st = "warmup"; msg = "O2 non calibré : lancer CAL_O2";
  } else if (now < 30000) {
    st = "warmup"; msg = "Démarrage";
  } else if (lastLeakResult == 0) {
    st = "leak"; msg = "Test d'étanchéité échoué";
  }
  strlcpy(s.st, st, sizeof s.st);
  strlcpy(s.msg, msg, sizeof s.msg);
}

// ---------------- sensor task ----------------
static void sensorTask(void*) {
  TickType_t lastWake = xTaskGetTickCount();
  uint32_t prevMs = millis(), secStart = prevMs, lastO2 = 0, lastRescan = prevMs;
  uint32_t lastCo2Count = 0, lastCo2Ms = 0;
  double volSec = 0, flowSum = 0, o2Sum = 0;
  int nFlow = 0, nO2 = 0, breathsSec = 0;
  bool satSec = false, errSec = false;
  uint32_t breathsTotal = 0, seq = 0;

  for (;;) {
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(FLOW_PERIOD_MS));
    uint32_t now = millis();
    double dt = (now - prevMs) / 1000.0;
    prevMs = now;
    if (dt <= 0 || dt > 0.1) dt = FLOW_PERIOD_MS / 1000.0;

    double dp = 0, sdpT = 0;
    bool dpOk = sensors.readDp(&dp, &sdpT);
    sensors.pollEnv(now);
    if (now - lastO2 >= O2_PERIOD_MS) {
      lastO2 = now;
      double mv;
      if (sensors.readO2mV(&mv)) { o2Sum += mv; nO2++; }
      if (calMode == CAL_LEAK) {
        double p;
        xSemaphoreTake(coreMux, portMAX_DELAY);
        if (calMode == CAL_LEAK && sensors.readPressureNow(&p)) leakStep(now, p);
        xSemaphoreGive(coreMux);
      }
    }
    if (now - lastRescan > 10000) {  // chamber cable re-plugged?
      lastRescan = now;
      const SensorPresence& h = sensors.present();
      if (!h.sdp || !h.ads || !h.bme || (S.co2Enabled && !h.stc)) sensors.rescan(S.co2Enabled);
    }

    xSemaphoreTake(coreMux, portMAX_DELAY);
    if (peakResetRequested) { peak.reset(); peakResetRequested = false; }
    const EnvReadings& env = sensors.env();
    double rho = vo2::airDensity(env.pHpa, env.gasT(), env.gasRh());
    double stpd = vo2::stpdFactor(env.pHpa, env.gasT(), env.gasRh());
    double flow = 0;
    if (dpOk) {
      if (dp > SDP_SAT_PA) satSec = true;
      flow = vo2::venturiFlowLps(dp - S.dpZeroPa, rho, venturiFromSettings());
      if (calMode == CAL_ZERO) { calSum += dp; calSum2 += dp * dp; calN++; }
    } else {
      errSec = true;
    }
    volSec += flow * dt * stpd;
    flowSum += flow;
    nFlow++;
    double tS = now / 1000.0;
    if (det.update(tS, flow, dt, stpd)) {
      const vo2::Breath& b = det.last();
      calBreathSeen = true;
      if (calMode == CAL_FLOW) {  // syringe strokes are not breaths
        syringe.add(b.volMeasL);
        pushEvent("{\"type\":\"cal\",\"what\":\"flow_stroke\",\"n\":%d,\"vol_l\":%.4f}",
                  syringe.strokes(), b.volMeasL);
      } else {
        breathsSec++;
        breathsTotal++;
        pushEvent("{\"type\":\"breath\",\"ms\":%lu,\"vt\":%.3f,\"te\":%.2f,\"pk\":%.2f}",
                  (unsigned long)now, b.volStpdL * vo2::stpdToBtps(env.pHpa),
                  b.tEnd - b.tStart, b.peakLps);
      }
    }
    if (det.inBreath()) calBreathSeen = true;

    if (calMode == CAL_ZERO && now - calT0 >= 3000) {
      double m = calN ? calSum / calN : 0;
      double sd = calN ? sqrt(fmax(0.0, calSum2 / calN - m * m)) : 99;
      char msg[120];
      if (calN < 100) calFinish(false, "zero", "no flow sensor reading");
      else if (fabs(m) > 3.0 || sd > 0.5 || calBreathSeen) {
        snprintf(msg, sizeof msg, "air not still (mean %.2f Pa, sd %.2f Pa)", m, sd);
        calFinish(false, "zero", msg);
      } else {
        S.dpZeroPa = m;
        saveRequested = true;
        snprintf(msg, sizeof msg, "zero %.3f Pa (sd %.3f)", m, sd);
        calFinish(true, "zero", msg);
      }
    }

    if (now - secStart >= 1000) {
      secStart += 1000;
      if (now - secStart > 3000) secStart = now;  // after a stall, resync
      bool o2ok = nO2 > 0;
      double o2mv = o2ok ? o2Sum / nO2 : 0;
      vo2::O2Cal oc;
      oc.mvPerHpa = S.o2MvPerHpa;
      oc.zeroMv = S.o2ZeroMv;
      double feo2 = (o2ok && oc.valid()) ? vo2::o2FractionDry(o2mv, oc, env.pHpa, env.gasT(), env.gasRh()) : 0;
      if (env.co2Count != lastCo2Count) { lastCo2Count = env.co2Count; lastCo2Ms = now; }
      bool co2ok = S.co2Enabled && env.co2Ok && now - lastCo2Ms < 3000;
      double co2DryRaw = co2ok ? vo2::co2FractionDry(env.co2WetPct / 100.0, env.pHpa, env.gasT(), env.gasRh()) : 0;
      double feco2 = co2DryRaw + S.co2OffsetPct / 100.0;
      if (feco2 < 0) feco2 = 0;

      applyCoreSettings();
      // 15 s mean flow for the automatic delay
      static double flowHist[15] = {0};
      static int fh = 0;
      flowHist[fh] = nFlow ? flowSum / nFlow : 0;
      fh = (fh + 1) % 15;
      double fm = 0;
      for (double x : flowHist) fm += x;
      int delayNow = S.gasDelayS >= 0 ? S.gasDelayS : autoGasDelay(fm / 15.0);
      agg.setGasDelay(delayNow);
      agg.setCo2Available(co2ok);
      agg.pushSecond(volSec, breathsSec, feo2, feco2, env.pHpa);

      Snapshot s;
      s.seq = ++seq;
      s.ms = now;
      s.w30 = agg.window(30);
      s.w15 = agg.window(15);
      if (!oc.valid()) { s.w30.valid = false; s.w15.valid = false; }
      peak.update(s.w30, tS);
      s.peak = peak;
      s.env = env;
      s.o2mv = o2mv;
      s.feo2Now = feo2;
      s.feco2Now = feco2;
      s.flowLps = nFlow ? flowSum / nFlow : 0;
      s.breaths = breathsTotal;
      uint32_t fl = 0;
      if (!oc.valid()) fl |= F_O2_UNCAL;
      if (!co2ok) fl |= F_NO_CO2;
      if (satSec) fl |= F_DP_SAT;
      if (errSec || !sensors.present().sdp) fl |= F_SDP_ERR;
      if (!env.bmeOk) fl |= F_NO_BME;
      if (!o2ok) fl |= F_NO_O2;
      if (oc.valid() && o2ok && (feo2 < 0.10 || feo2 > 0.215)) fl |= F_O2_RANGE;
      if (calMode != CAL_NONE) fl |= F_CAL;
      s.flags = fl;
      s.gasDelayS = delayNow;
      s.leak = lastLeakResult;
      setStatus(s, now, oc.valid(), o2ok, errSec);

      if (calMode != CAL_NONE) calStepSecond(now, o2mv, o2ok, env, co2ok, co2DryRaw);
      xSemaphoreGive(coreMux);
      xQueueSend(snapQ, &s, 0);

      volSec = flowSum = o2Sum = 0;
      nFlow = nO2 = breathsSec = 0;
      satSec = errSec = false;
    } else {
      xSemaphoreGive(coreMux);
    }
  }
}

// ---------------- JSON ----------------
void flagsText(uint32_t f, String& out) {
  static const char* names[] = {"o2_uncal", "no_co2", "dp_sat", "sdp_err",
                                "no_bme", "o2_range", "no_o2", "cal"};
  out = "";
  for (int i = 0; i < 8; ++i)
    if (f & (1u << i)) { if (out.length()) out += '|'; out += names[i]; }
}

// Protocol v1 (see mask/PROTOCOL.md and dashboard/treadmill_vo2.py):
// `v`, `st`, `msg`, `ve`, `vo2`, `vco2`, `rer`, `feo2` (%), `feco2` (%), `rf`, `vt`,
// `leak`; gas values only when meaningful. Extra keys are ignored by the Pi.
static void jnum(String& o, const char* k, double v, int dec) {
  char b[48];
  snprintf(b, sizeof b, ",\"%s\":%.*f", k, dec, v);
  o += b;
}

void snapshotJson(const Snapshot& s, String& out) {
  const vo2::WindowResult& w = s.w30;
  double kg = S.massKg > 0 ? S.massKg : 70;
  bool co2 = !(s.flags & F_NO_CO2);
  bool ok = w.valid;
  String fl;
  flagsText(s.flags, fl);
  out.reserve(900);
  out = "{\"v\":1";
  jnum(out, "seq", s.seq, 0);
  out += ",\"st\":\"" + String(s.st) + "\",\"msg\":\"" + String(s.msg) + "\"";
  if (s.leak >= 0) out += s.leak ? ",\"leak\":true" : ",\"leak\":false";
  if (w.seconds > 0) {
    jnum(out, "ve", w.veBtps, 1);
    jnum(out, "rf", w.rf, 1);
    jnum(out, "vt", w.vtBtps, 2);
  }
  if (!(s.flags & F_O2_UNCAL) && w.feo2 > 0) jnum(out, "feo2", w.feo2 * 100.0, 2);
  if (co2) jnum(out, "feco2", w.feco2 * 100.0, 2);
  if (ok) {
    jnum(out, "vo2", w.gx.vo2, 0);
    jnum(out, "vo2kg", w.gx.vo2 / kg, 1);
    jnum(out, "veq_o2", w.veqO2, 1);
    jnum(out, "vo2_15", s.w15.gx.vo2, 0);
    jnum(out, "ve_15", s.w15.veBtps, 1);
    if (s.peak.vo2 > 0) { jnum(out, "peak_vo2", s.peak.vo2, 0); jnum(out, "peak_vo2kg", s.peak.vo2 / kg, 1); }
    if (co2) {
      jnum(out, "vco2", w.gx.vco2, 0);
      jnum(out, "rer", w.gx.rer, 2);
      jnum(out, "veq_co2", w.veqCO2, 1);
      jnum(out, "rer_15", s.w15.gx.rer, 2);
      if (s.peak.vo2 > 0) jnum(out, "peak_rer", s.peak.rer, 2);
    }
  }
  jnum(out, "ms", s.ms, 0);
  jnum(out, "valid", ok ? 1 : 0, 0);
  jnum(out, "win", w.seconds, 0);
  jnum(out, "sess", s.session ? 1 : 0, 0);
  jnum(out, "sess_s", s.sessionS, 0);
  jnum(out, "p", s.env.pHpa, 1);
  jnum(out, "t", s.env.gasT(), 1);
  jnum(out, "rh", s.env.gasRh(), 0);
  jnum(out, "o2mv", s.o2mv, 4);
  if (!(s.flags & F_O2_UNCAL)) jnum(out, "feo2_now", s.feo2Now * 100.0, 2);
  if (co2) jnum(out, "feco2_now", s.feco2Now * 100.0, 2);
  jnum(out, "flow", s.flowLps, 3);
  jnum(out, "breaths", s.breaths, 0);
  jnum(out, "mass", kg, 1);
  jnum(out, "gas_delay", s.gasDelayS, 0);
  jnum(out, "heat", s.heaterPct, 0);
  out += ",\"flags\":\"" + fl + "\"}";
}

static String csvRow(const Snapshot& s) {
  char buf[400];
  const vo2::WindowResult& w = s.w30;
  double kg = S.massKg > 0 ? S.massKg : 70;
  snprintf(buf, sizeof buf,
           "%lu,%.2f,%.3f,%.1f,%.5f,%.5f,%.0f,%.0f,%.3f,%.2f,%.2f,%.2f,%.0f,%.1f,%.2f,%.1f,%.4f,%.3f,%lu",
           (unsigned long)s.ms, w.veBtps, w.vtBtps, w.rf, w.feo2, w.feco2, w.gx.vo2, w.gx.vco2,
           w.gx.rer, w.gx.vo2 / kg, w.veqO2, w.veqCO2, s.w15.gx.vo2, s.env.pHpa, s.env.gasT(),
           s.env.gasRh(), s.o2mv, s.flowLps, (unsigned long)s.flags);
  return buf;
}

void emitLine(const String& line) {
  Serial.println(line);
  netSend(line);
}

// ---------------- sessions ----------------
static void sessionStart(const char* why) {
  if (sessionOn) return;
  sessionOn = true;
  sessionStartMs = millis();
  peakResetRequested = true;
  String name;
  uint32_t epoch = epochAtBoot ? epochAtBoot + millis() / 1000 : 0;
  bool ok = logStart(epoch, name);
  emitLine(String("EV {\"type\":\"session\",\"event\":\"start\",\"why\":\"") + why +
           "\",\"file\":\"" + (ok ? name : String("")) + "\"}");
}

static void sessionStop(const char* why) {
  if (!sessionOn) return;
  sessionOn = false;
  String name = logCurrent();
  logStop();
  Snapshot s;
  xSemaphoreTake(gLiveMux, portMAX_DELAY);
  s = gLive;
  xSemaphoreGive(gLiveMux);
  char buf[260];
  double kg = S.massKg > 0 ? S.massKg : 70;
  snprintf(buf, sizeof buf,
           "EV {\"type\":\"session\",\"event\":\"stop\",\"why\":\"%s\",\"file\":\"%s\",\"dur_s\":%lu,"
           "\"peak_vo2\":%.0f,\"peak_vo2kg\":%.2f,\"peak_rer\":%.3f,\"peak_ve\":%.1f}",
           why, name.c_str(), (unsigned long)((millis() - sessionStartMs) / 1000), s.peak.vo2,
           s.peak.vo2 / kg, s.peak.rer, s.peak.ve);
  emitLine(buf);
}

static void handleSnapshot(Snapshot& s) {
  // Auto start: SESSION_AUTO_START_BREATHS breaths in the last 30 s.
  uint32_t now = millis();
  static uint32_t lastBreathCount = 0;
  while (lastBreathCount < s.breaths) {
    lastBreathCount++;
    recentBreaths[recentHead] = now;
    recentHead = (recentHead + 1) % 32;
    lastBreathMs = now;
  }
  int recent = 0;
  for (int i = 0; i < 32; ++i)
    if (recentBreaths[i] && now - recentBreaths[i] < 30000) recent++;
  if (!sessionOn && recent >= SESSION_AUTO_START_BREATHS && !(s.flags & F_CAL)) sessionStart("auto");
  if (sessionOn && now - lastBreathMs > SESSION_IDLE_STOP_S * 1000UL) sessionStop("idle");

  s.session = sessionOn;
  s.sessionS = sessionOn ? (now - sessionStartMs) / 1000 : 0;
  xSemaphoreTake(gLiveMux, portMAX_DELAY);
  gLive = s;
  xSemaphoreGive(gLiveMux);

  String js;
  snapshotJson(s, js);
  emitLine(js);
  if (sessionOn) logRow(csvRow(s));
}

// ---------------- commands ----------------
static void printHelp(Print& o) {
  o.println(F("[HELP] commands (one per line, case-insensitive):"));
  o.println(F("  hello                 Pi heartbeat, answers $HELLO"));
  o.println(F("  status                sensors, calibration, Wi-Fi, flash"));
  o.println(F("  get [key] | cfg_dump  show settings"));
  o.println(F("  set <key> <value>     change a setting (saved)"));
  o.println(F("  mass <kg>             body mass for mL/kg/min"));
  o.println(F("  time <unix_epoch>     wall clock for log file headers"));
  o.println(F("  zero                  flow sensor zero (no airflow, 3 s)"));
  o.println(F("  cal o2                O2 in ambient air (mask off, chamber flushed, 10 s)"));
  o.println(F("  cal co2 [ref_pct]     CO2 in outdoor air, default 0.04 % (15 s)"));
  o.println(F("  cal flow <litres>     start syringe calibration, then 5+ strokes"));
  o.println(F("  cal flow end|cancel   compute / abort syringe calibration"));
  o.println(F("  cal leak | LEAK_TEST  seal test: cap chamber outlet, puff, hold breath"));
  o.println(F("  CAL_O2 | PING         protocol v1 aliases (Pi dashboard)"));
  o.println(F("  start | stop          start / stop a recorded session"));
  o.println(F("  mark [text]           put a marker in the stream and log"));
  o.println(F("  sessions | rm <file>  list / delete flash logs"));
  o.println(F("  wifi <ssid> <pass>    join a Wi-Fi network (sets wifi=1)"));
  o.println(F("  reboot"));
}

static void printStatus(Print& o) {
  const SensorPresence& h = sensors.present();
  Snapshot s;
  xSemaphoreTake(gLiveMux, portMAX_DELAY);
  s = gLive;
  xSemaphoreGive(gLiveMux);
  String fl;
  flagsText(s.flags, fl);
  o.printf("[STATUS] fw=%s up=%lus sdp=%d ads=%d bme=%d sht=%d stc=%d sdp_err=%lu\n", FW_VERSION,
           (unsigned long)(millis() / 1000), h.sdp, h.ads, h.bme, h.sht, h.stc,
           (unsigned long)sensors.dpErrors());
  o.printf("[STATUS] o2_k=%.6f co2_off=%.3f kcal=%.4f dp_zero=%.3f venturi=%.1f/%.1fmm flags=%s\n",
           S.o2MvPerHpa, S.co2OffsetPct, S.kCal, S.dpZeroPa, S.d1Mm, S.d2Mm, fl.c_str());
  o.printf("[STATUS] session=%d file=%s flash_free=%lu %s\n", sessionOn, logCurrent().c_str(),
           (unsigned long)logFreeBytes(), netInfo().c_str());
}

void processCommand(const String& lineIn, Print& o) {
  String line = lineIn;
  line.trim();
  if (!line.length()) return;
  int sp = line.indexOf(' ');
  String cmd = (sp < 0 ? line : line.substring(0, sp));
  String arg = (sp < 0 ? String("") : line.substring(sp + 1));
  cmd.toLowerCase();
  arg.trim();

  // Protocol v1 commands from treadmill_vo2.py
  if (cmd == "cal_o2") return processCommand("cal o2", o);
  if (cmd == "leak_test") return processCommand("cal leak", o);
  if (cmd == "ping") { o.printf("$PONG,%s\n", FW_VERSION); return; }
  if (cmd == "help" || cmd == "?") return printHelp(o);
  if (cmd == "hello") { o.printf("$HELLO,%s\n", FW_VERSION); return; }
  if (cmd == "status") return printStatus(o);
  if (cmd == "cfg_dump" || (cmd == "get" && !arg.length())) return settingsDump(o);
  if (cmd == "get") {
    if (!settingsKnown(arg)) { o.printf("[ERR] unknown key %s\n", arg.c_str()); return; }
    o.printf("[CONFIG] %s=%s\n", arg.c_str(), settingsGet(arg).c_str());
    return;
  }
  if (cmd == "set" || cmd == "mass") {
    String key, val;
    if (cmd == "mass") { key = "mass"; val = arg; }
    else {
      int s2 = arg.indexOf(' ');
      if (s2 < 0) { o.println(F("[ERR] usage: set <key> <value>")); return; }
      key = arg.substring(0, s2);
      val = arg.substring(s2 + 1);
      val.trim();
    }
    xSemaphoreTake(coreMux, portMAX_DELAY);
    bool ok = settingsSet(key, val);
    applyCoreSettings();
    xSemaphoreGive(coreMux);
    if (ok) o.printf("[CONFIG] %s=%s\n", key.c_str(), settingsGet(key).c_str());
    else o.printf("[ERR] bad key or value: %s %s\n", key.c_str(), val.c_str());
    return;
  }
  if (cmd == "time") {
    uint32_t e = (uint32_t)strtoul(arg.c_str(), nullptr, 10);
    if (e > 1600000000UL) { epochAtBoot = e - millis() / 1000; o.println(F("[OK] time set")); }
    else o.println(F("[ERR] usage: time <unix_epoch>"));
    return;
  }
  if (cmd == "zero" || cmd == "cal") {
    String what = cmd == "zero" ? String("zero") : arg;
    what.toLowerCase();
    xSemaphoreTake(coreMux, portMAX_DELAY);
    bool busy = calMode != CAL_NONE && calMode != CAL_FLOW;
    String reply;
    if (what.startsWith("flow end")) {
      double k, cv;
      int kept;
      if (calMode != CAL_FLOW) reply = "[ERR] no flow calibration running";
      else if (syringe.result(S.kCal, &k, &cv, &kept) && k >= 0.5 && k <= 2.0) {
        char m[160];
        snprintf(m, sizeof m, "kcal %.4f -> %.4f from %d strokes (CV %.1f %%)", S.kCal, k, kept, cv);
        S.kCal = k;
        saveRequested = true;
        calFinish(true, "flow", m);
        reply = String("[OK] ") + m;
      } else {
        calFinish(false, "flow", "not enough consistent strokes (need 3 within 8 % of the median)");
        reply = "[ERR] flow calibration failed";
      }
    } else if (what.startsWith("flow cancel")) {
      if (calMode == CAL_FLOW) calFinish(false, "flow", "cancelled");
      reply = "[OK] cancelled";
    } else if (busy) {
      reply = "[ERR] a calibration is already running";
    } else if (what == "zero") {
      calBegin(CAL_ZERO, false);
      reply = "[OK] zero: keep the air still for 3 s";
    } else if (what == "leak") {
      calBegin(CAL_LEAK, false);
      reply = "[OK] leak: cap the chamber outlet, breathe out gently, then hold your breath";
    } else if (what == "o2") {
      calBegin(CAL_O2, false);
      reply = "[OK] o2: ambient air for 10 s, no breathing into the mask";
    } else if (what.startsWith("co2")) {
      double ref = what.length() > 3 ? what.substring(3).toDouble() : 0.04;
      if (ref <= 0 || ref > 1) ref = 0.04;
      calBegin(CAL_CO2, false, ref);
      reply = "[OK] co2: outdoor air for 15 s";
    } else if (what.startsWith("flow")) {
      double l = what.substring(4).toDouble();
      if (l < 0.5 || l > 5) l = 3.0;
      flowSyringeL = l;
      syringe.start(l);
      calBegin(CAL_FLOW, false);
      reply = "[OK] flow: push the syringe through the Venturi 5+ times, then `cal flow end`";
    } else {
      reply = "[ERR] usage: zero | cal o2 | cal co2 [ref] | cal flow <L> | cal flow end|cancel";
    }
    xSemaphoreGive(coreMux);
    o.println(reply);
    return;
  }
  if (cmd == "start") { sessionStart("command"); o.println(F("[OK] session started")); return; }
  if (cmd == "stop") { sessionStop("command"); o.println(F("[OK] session stopped")); return; }
  if (cmd == "mark") {
    String t = arg;
    t.replace("\"", "'");
    emitLine(String("EV {\"type\":\"mark\",\"ms\":") + millis() + ",\"text\":\"" + t + "\"}");
    if (sessionOn) logRow(String("# mark ") + millis() + " " + t);
    o.println(F("[OK] mark"));
    return;
  }
  if (cmd == "sessions") { String j; logListJson(j); o.println(j); return; }
  if (cmd == "rm") { o.println(logRemove(arg) ? F("[OK] removed") : F("[ERR] cannot remove")); return; }
  if (cmd == "wifi") {
    int s2 = arg.indexOf(' ');
    String ssid = s2 < 0 ? arg : arg.substring(0, s2);
    String pass = s2 < 0 ? String("") : arg.substring(s2 + 1);
    settingsSet("ssid", ssid);
    settingsSet("pass", pass);
    settingsSet("wifi", "1");
    o.println(F("[OK] Wi-Fi saved, rebooting to apply"));
    delay(200);
    ESP.restart();
    return;
  }
  if (cmd == "reboot") { o.println(F("[OK] rebooting")); delay(200); ESP.restart(); return; }
  o.printf("[ERR] unknown command '%s' (try help)\n", cmd.c_str());
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(SERIAL_BAUD);
#if ARDUINO_USB_MODE
  Serial.setTxTimeoutMs(0);  // never block when the Pi is not reading (Feather v12.2 lesson)
#endif
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);
  uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 1500) delay(10);

  settingsLoad();
  gLiveMux = xSemaphoreCreateMutex();
  coreMux = xSemaphoreCreateMutex();
  snapQ = xQueueCreate(4, sizeof(Snapshot));
  eventQ = xQueueCreate(16, sizeof(EventMsg));

  if (!logBegin()) Serial.println(F("[ERR] LittleFS mount failed: no local logs"));
  heaterBegin();
  sensors.begin(S.co2Enabled);
  applyCoreSettings();
  const SensorPresence& h = sensors.present();
  Serial.printf("$HELLO,%s\n", FW_VERSION);
  Serial.printf("[BOOT] sdp=%d ads=%d bme=%d sht=%d stc=%d o2_cal=%d\n", h.sdp, h.ads, h.bme,
                h.sht, h.stc, S.o2MvPerHpa > 0);

  xTaskCreatePinnedToCore(sensorTask, "sensors", 8192, nullptr, 3, nullptr, 1);
  netBegin();
}

static void bootCalibrations() {
  static bool zeroDone = false, o2Done = false, co2Done = false;
  uint32_t now = millis();
  if (!zeroDone && now > 2000) {
    zeroDone = true;
    xSemaphoreTake(coreMux, portMAX_DELAY);
    if (calMode == CAL_NONE) calBegin(CAL_ZERO, true);
    xSemaphoreGive(coreMux);
  }
  // Auto O2 only refreshes an existing calibration (+/- 8 %), never creates one:
  // a chamber still full of expired air would give a wrong first calibration.
  if (!o2Done && now > 20000) {
    o2Done = true;
    if (S.autoO2Cal && S.o2MvPerHpa > 0) {
      xSemaphoreTake(coreMux, portMAX_DELAY);
      if (calMode == CAL_NONE) calBegin(CAL_O2, true);
      xSemaphoreGive(coreMux);
    }
  }
  // CO2 zero at ambient air at each boot (Sensirion STC31-C guide), accepted
  // only if the reading is within 0.3 % of the stored offset.
  if (!co2Done && now > 35000) {
    co2Done = true;
    if (S.autoO2Cal && S.co2Enabled) {
      xSemaphoreTake(coreMux, portMAX_DELAY);
      if (calMode == CAL_NONE) calBegin(CAL_CO2, true, 0.04);
      xSemaphoreGive(coreMux);
    }
  }
}

// Anti-condensation heater: slow integral control on the chamber RH.
static int heaterPct = 0;

static void heaterBegin() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_HEATER, HEATER_PWM_HZ, 8);
#else
  ledcSetup(0, HEATER_PWM_HZ, 8);
  ledcAttachPin(PIN_HEATER, 0);
#endif
  heaterWrite(0);
}
static void heaterWrite(int pct) {
  uint32_t duty = (uint32_t)(255 * pct / 100);
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_HEATER, duty);
#else
  ledcWrite(0, duty);
#endif
}
static void heaterUpdate(const EnvReadings& env) {
  static double acc = 0;
  int maxPct = constrain(S.heaterMaxPct, 0, HEATER_MAX_PCT);
  if (maxPct == 0 || !env.shtOk) {
    acc = 0;
  } else {
    acc += 1.0 * (env.shtRh - S.heaterRh);  // %/s per % RH above target
    acc = constrain(acc, 0.0, (double)maxPct);
  }
  int pct = (int)lround(acc);
  if (pct != heaterPct) { heaterPct = pct; heaterWrite(pct); }
}

void loop() {
  static String serialBuf;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialBuf.length()) {
        lastPiContactMs = millis();
        processCommand(serialBuf, Serial);
        serialBuf = "";
      }
    } else if (serialBuf.length() < 200) {
      serialBuf += c;
    }
  }

  EventMsg ev;
  while (xQueueReceive(eventQ, &ev, 0) == pdTRUE) emitLine(ev.text);

  Snapshot s;
  while (xQueueReceive(snapQ, &s, 0) == pdTRUE) {
    heaterUpdate(s.env);
    s.heaterPct = heaterPct;
    handleSnapshot(s);
    digitalWrite(PIN_LED, (s.seq & 1) ? LOW : HIGH);  // 0.5 Hz blink = alive
  }

  if (saveRequested) { saveRequested = false; settingsSave(); }
  bootCalibrations();
  netLoop(lastPiContactMs);
  delay(2);
}
