// vo2_core.cpp — see vo2_core.h
#include "vo2_core.h"
#include <math.h>

namespace vo2 {

static const double PI_D = 3.14159265358979323846;

double satVaporPressureHpa(double tC) {
  return 6.1121 * exp((18.678 - tC / 234.5) * (tC / (257.14 + tC)));
}

double vaporPressureHpa(double tC, double rhPct) {
  if (rhPct < 0) rhPct = 0;
  if (rhPct > 100) rhPct = 100;
  return satVaporPressureHpa(tC) * rhPct / 100.0;
}

double airDensity(double pHpa, double tC, double rhPct) {
  const double Rd = 287.058, Rv = 461.495;
  double tK = tC + T_STD_K;
  double pv = vaporPressureHpa(tC, rhPct) * 100.0;
  double pd = pHpa * 100.0 - pv;
  return pd / (Rd * tK) + pv / (Rv * tK);
}

double stpdFactor(double pHpa, double tC, double rhPct) {
  double pv = vaporPressureHpa(tC, rhPct);
  return (pHpa - pv) / P_STD_HPA * T_STD_K / (T_STD_K + tC);
}

double stpdToBtps(double pHpa) {
  return P_STD_HPA / (pHpa - PH2O_37C_HPA) * (T_STD_K + 37.0) / T_STD_K;
}

static double throatAreaM2(const Venturi& v) {
  double d = v.d2Mm / 1000.0;
  return PI_D * d * d / 4.0;
}
static double betaTerm(const Venturi& v) {
  double b = v.d2Mm / v.d1Mm;
  return 1.0 - b * b * b * b;
}

double venturiFlowLps(double dpPa, double rho, const Venturi& v) {
  if (dpPa <= v.deadbandPa || dpPa <= 0 || rho <= 0 || v.d1Mm <= v.d2Mm) return 0.0;
  double q = v.cd * throatAreaM2(v) * sqrt(2.0 * dpPa / (rho * betaTerm(v)));
  return q * 1000.0 * v.kCal;
}

double venturiDpPa(double flowLps, double rho, const Venturi& v) {
  if (flowLps <= 0 || v.kCal <= 0) return 0.0;
  double q = flowLps / 1000.0 / v.kCal;
  double k = v.cd * throatAreaM2(v);
  double s = q / k;
  return s * s * rho * betaTerm(v) / 2.0;
}

O2Cal calibrateO2(double mvAir, double pHpa, double tC, double rhPct, double zeroMv) {
  O2Cal c;
  c.zeroMv = zeroMv;
  double ppO2 = FIO2_DRY * (pHpa - vaporPressureHpa(tC, rhPct));
  if (ppO2 > 0 && mvAir - zeroMv > 0) c.mvPerHpa = (mvAir - zeroMv) / ppO2;
  return c;
}

double o2FractionDry(double mv, const O2Cal& cal, double pHpa, double tC, double rhPct) {
  if (!cal.valid()) return 0.0;
  double ppO2 = (mv - cal.zeroMv) / cal.mvPerHpa;
  double pDry = pHpa - vaporPressureHpa(tC, rhPct);
  return pDry > 0 ? ppO2 / pDry : 0.0;
}

double co2FractionDry(double wetFraction, double pHpa, double tC, double rhPct) {
  double pDry = pHpa - vaporPressureHpa(tC, rhPct);
  return pDry > 0 ? wetFraction * pHpa / pDry : 0.0;
}

GasExchange haldane(double ve, double feo2, double feco2, double fio2, double fico2) {
  GasExchange g;
  if (ve <= 0) return g;
  g.viStpd = ve * (1.0 - feo2 - feco2) / (1.0 - fio2 - fico2);
  g.vo2 = (g.viStpd * fio2 - ve * feo2) * 1000.0;
  g.vco2 = (ve * feco2 - g.viStpd * fico2) * 1000.0;
  g.rer = g.vo2 > 0 ? g.vco2 / g.vo2 : 0.0;
  g.ok = g.vo2 > 0;
  return g;
}

GasExchange haldaneAssumedRer(double ve, double feo2, double rer, double fio2, double fico2) {
  // Fixed point: FeCO2 such that VCO2 / VO2 == rer. Converges in a few steps.
  double feco2 = rer * (fio2 - feo2) + fico2;
  GasExchange g;
  for (int i = 0; i < 20; ++i) {
    g = haldane(ve, feo2, feco2, fio2, fico2);
    if (!g.ok) return g;
    feco2 = (rer * g.vo2 / 1000.0 + g.viStpd * fico2) / ve;
  }
  return haldane(ve, feo2, feco2, fio2, fico2);
}

bool BreathDetector::update(double tS, double flow, double dtS, double stpd) {
  if (waitQuiet_) {
    if (flow >= cfg_.stopLps) return false;
    waitQuiet_ = false;
  }
  if (!active_) {
    if (flow <= cfg_.startLps) return false;
    active_ = true;
    belowS_ = 0;
    cur_ = Breath();
    cur_.tStart = tS - dtS;
  }
  if (flow > 0) {
    cur_.volMeasL += flow * dtS;
    cur_.volStpdL += flow * dtS * stpd;
  }
  if (flow > cur_.peakLps) cur_.peakLps = flow;

  if (flow < cfg_.stopLps) {
    belowS_ += dtS;
    if (belowS_ >= cfg_.stopHoldS) {
      active_ = false;
      cur_.tEnd = tS - belowS_;
      double dur = cur_.tEnd - cur_.tStart;
      if (dur >= cfg_.minDurS && cur_.volMeasL >= cfg_.minVolL) {
        last_ = cur_;
        return true;
      }
      rejected_++;
      return false;
    }
  } else {
    belowS_ = 0;
  }
  if (tS - cur_.tStart > cfg_.maxDurS) {  // continuous flow: not a breath
    active_ = false;
    waitQuiet_ = true;
    rejected_++;
  }
  return false;
}

void Aggregator::pushSecond(double vol, int breaths, double feo2, double feco2, double p) {
  r_[head_] = Rec{vol, breaths, feo2, feco2, p};
  head_ = (head_ + 1) % N;
  if (n_ < N) n_++;
}

WindowResult Aggregator::window(int seconds) const {
  WindowResult w;
  int m = seconds;
  if (m > n_ - delay_) m = n_ - delay_;
  if (m > N - delay_) m = N - delay_;
  if (m <= 0) return w;
  w.seconds = m;
  double vol = 0, wo2 = 0, wco2 = 0, so2 = 0, sco2 = 0, p = 0;
  int breaths = 0;
  for (int i = 0; i < m; ++i) {
    Rec gas = at(i);
    Rec flow = at(i + delay_);
    vol += flow.vol;
    breaths += flow.breaths;
    wo2 += flow.vol * gas.feo2;
    wco2 += flow.vol * gas.feco2;
    so2 += gas.feo2;
    sco2 += gas.feco2;
    p += gas.p;
  }
  p /= m;
  w.feo2 = vol > 1e-6 ? wo2 / vol : so2 / m;
  w.feco2 = vol > 1e-6 ? wco2 / vol : sco2 / m;
  w.veStpd = vol * 60.0 / m;
  w.veBtps = w.veStpd * stpdToBtps(p);
  w.rf = breaths * 60.0 / m;
  w.vtBtps = breaths > 0 ? w.veBtps / w.rf : 0.0;
  w.gx = co2_ ? haldane(w.veStpd, w.feo2, w.feco2)
              : haldaneAssumedRer(w.veStpd, w.feo2, assumedRer_);
  if (w.gx.ok) {
    w.veqO2 = w.veBtps / (w.gx.vo2 / 1000.0);
    if (w.gx.vco2 > 0) w.veqCO2 = w.veBtps / (w.gx.vco2 / 1000.0);
  }
  w.valid = w.gx.ok && w.veStpd > 2.0 && w.feo2 > 0.10 && w.feo2 < FIO2_DRY;
  return w;
}

void PeakTracker::update(const WindowResult& w, double t) {
  if (!w.valid || w.gx.vo2 <= vo2) return;
  vo2 = w.gx.vo2;
  vco2 = w.gx.vco2;
  rer = w.gx.rer;
  ve = w.veBtps;
  tS = t;
}

bool SyringeCal::result(double oldK, double* newK, double* cvPct, int* kept) const {
  if (n_ < 3) return false;
  double s[32];
  for (int i = 0; i < n_; ++i) s[i] = v_[i];
  for (int i = 1; i < n_; ++i)  // insertion sort, n <= 32
    for (int j = i; j > 0 && s[j] < s[j - 1]; --j) {
      double t = s[j]; s[j] = s[j - 1]; s[j - 1] = t;
    }
  double med = (n_ % 2) ? s[n_ / 2] : 0.5 * (s[n_ / 2 - 1] + s[n_ / 2]);
  double sum = 0, sum2 = 0;
  int k = 0;
  for (int i = 0; i < n_; ++i) {
    if (fabs(v_[i] - med) <= 0.08 * med) { sum += v_[i]; sum2 += v_[i] * v_[i]; k++; }
  }
  if (kept) *kept = k;
  if (k < 3 || sum <= 0) return false;
  double mean = sum / k;
  double var = sum2 / k - mean * mean;
  if (cvPct) *cvPct = var > 0 ? 100.0 * sqrt(var) / mean : 0.0;
  if (newK) *newK = oldK * volL_ / mean;
  return true;
}

double acsmRunningVo2(double speedKmh, double gradePct) {
  double v = speedKmh * 1000.0 / 60.0;
  return 0.2 * v + 0.9 * v * gradePct / 100.0 + 3.5;
}

}  // namespace vo2
