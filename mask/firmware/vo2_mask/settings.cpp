// settings.cpp — NVS-backed parameter table
#include "settings.h"
#include <Preferences.h>

Settings S;

namespace {

enum Kind { K_DBL, K_INT, K_STR };
struct Param {
  const char* key;
  Kind kind;
  void* ptr;
  double lo, hi;
  bool secret;
};

Param PARAMS[] = {
    {"d1", K_DBL, &S.d1Mm, 5, 60, false},
    {"d2", K_DBL, &S.d2Mm, 3, 50, false},
    {"cd", K_DBL, &S.cd, 0.5, 1.2, false},
    {"kcal", K_DBL, &S.kCal, 0.5, 2.0, false},
    {"deadband", K_DBL, &S.deadbandPa, 0, 5, false},
    {"dp_zero", K_DBL, &S.dpZeroPa, -5, 5, false},
    {"br_start", K_DBL, &S.brStartLps, 0.01, 2, false},
    {"br_stop", K_DBL, &S.brStopLps, 0.0, 1, false},
    {"o2_k", K_DBL, &S.o2MvPerHpa, 0, 1, false},
    {"o2_zero", K_DBL, &S.o2ZeroMv, -2, 2, false},
    {"co2", K_INT, &S.co2Enabled, 0, 1, false},
    {"co2_off", K_DBL, &S.co2OffsetPct, -2, 2, false},
    {"rer", K_DBL, &S.assumedRer, 0.7, 1.3, false},
    {"gas_delay", K_INT, &S.gasDelayS, -1, 30, false},
    {"chamber_l", K_DBL, &S.chamberL, 0, 10, false},
    {"gas_lag", K_DBL, &S.gasLagS, 0, 20, false},
    {"mass", K_DBL, &S.massKg, 30, 200, false},
    {"auto_o2", K_INT, &S.autoO2Cal, 0, 1, false},
    {"heater_max", K_INT, &S.heaterMaxPct, 0, 50, false},
    {"heater_rh", K_DBL, &S.heaterRh, 40, 98, false},
    {"wifi", K_INT, &S.wifiEnabled, 0, 2, false},
    {"ssid", K_STR, &S.ssid, 0, 0, false},
    {"pass", K_STR, &S.pass, 0, 0, true},
    {"ap_pass", K_STR, &S.apPass, 0, 0, true},
    {"pi_host", K_STR, &S.piHost, 0, 0, false},
    {"udp_port", K_INT, &S.udpPort, 1, 65535, false},
};
const int NPARAMS = sizeof(PARAMS) / sizeof(PARAMS[0]);

Param* find(const String& key) {
  for (int i = 0; i < NPARAMS; ++i)
    if (key.equalsIgnoreCase(PARAMS[i].key)) return &PARAMS[i];
  return nullptr;
}

String valueOf(const Param& p, bool reveal) {
  switch (p.kind) {
    case K_DBL: return String(*(double*)p.ptr, 6);
    case K_INT: return String(*(int*)p.ptr);
    default:
      if (p.secret && !reveal) return ((String*)p.ptr)->length() ? "***" : "";
      return *(String*)p.ptr;
  }
}

}  // namespace

void settingsLoad() {
  Preferences prefs;
  prefs.begin("vo2mask", true);
  for (int i = 0; i < NPARAMS; ++i) {
    Param& p = PARAMS[i];
    if (!prefs.isKey(p.key)) continue;
    switch (p.kind) {
      case K_DBL: *(double*)p.ptr = prefs.getDouble(p.key, *(double*)p.ptr); break;
      case K_INT: *(int*)p.ptr = prefs.getInt(p.key, *(int*)p.ptr); break;
      case K_STR: *(String*)p.ptr = prefs.getString(p.key, *(String*)p.ptr); break;
    }
  }
  prefs.end();
}

void settingsSave() {
  Preferences prefs;
  prefs.begin("vo2mask", false);
  for (int i = 0; i < NPARAMS; ++i) {
    Param& p = PARAMS[i];
    switch (p.kind) {
      case K_DBL: prefs.putDouble(p.key, *(double*)p.ptr); break;
      case K_INT: prefs.putInt(p.key, *(int*)p.ptr); break;
      case K_STR: prefs.putString(p.key, *(String*)p.ptr); break;
    }
  }
  prefs.end();
}

bool settingsSet(const String& key, const String& value) {
  Param* p = find(key);
  if (!p) return false;
  if (p->kind == K_STR) {
    *(String*)p->ptr = value;
  } else {
    double v = value.toDouble();
    if (!(v >= p->lo && v <= p->hi)) return false;  // also rejects NaN
    if (p->kind == K_DBL) *(double*)p->ptr = v;
    else *(int*)p->ptr = (int)lround(v);
  }
  settingsSave();
  return true;
}

bool settingsKnown(const String& key) { return find(key) != nullptr; }

String settingsGet(const String& key) {
  Param* p = find(key);
  return p ? valueOf(*p, false) : String();
}

void settingsDump(Print& out) {
  for (int i = 0; i < NPARAMS; ++i)
    out.printf("[CONFIG] %s=%s\n", PARAMS[i].key, valueOf(PARAMS[i], false).c_str());
}

void settingsJson(String& out) {
  out = "{";
  for (int i = 0; i < NPARAMS; ++i) {
    if (i) out += ',';
    out += '"';
    out += PARAMS[i].key;
    out += "\":";
    if (PARAMS[i].kind == K_STR) {
      String v = valueOf(PARAMS[i], false);
      v.replace("\\", "\\\\");
      v.replace("\"", "\\\"");
      out += '"' + v + '"';
    } else {
      out += valueOf(PARAMS[i], false);
    }
  }
  out += '}';
}
