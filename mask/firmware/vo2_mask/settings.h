// settings.h — runtime parameters stored in NVS (survive reboots and reflash)
// Same idea as the Feather v12: every tunable is `set <key> <value>` from the
// Pi, the serial monitor or the web page, and is echoed `[CONFIG] key=value`.
#pragma once
#include <Arduino.h>

struct Settings {
  // Venturi + flow
  double d1Mm = 30.0, d2Mm = 19.0, cd = 0.98, kCal = 1.0;
  double deadbandPa = 0.15;
  double dpZeroPa = 0.0;
  double brStartLps = 0.12, brStopLps = 0.04;
  // O2 cell (0 = not calibrated)
  double o2MvPerHpa = 0.0, o2ZeroMv = 0.0;
  // CO2
  int co2Enabled = 1;          // 0 = no STC31, use assumed RER
  double co2OffsetPct = 0.0;   // software offset from "cal co2"
  double assumedRer = 0.95;
  // Physiology / timing
  // Gas readings lag the flow. -1 = auto: gasLagS + chamber volume / flow
  // (5.2 L at 30 L/min adds ~10 s, at 120 L/min under 3 s).
  int gasDelayS = -1;
  double chamberL = 5.2;       // mixing chamber 4.0 L + 1.5 m breathing tube 1.2 L
  double gasLagS = 3.0;        // sensor response + tube transport
  double massKg = 70.0;        // pushed by the Pi from Nolio / treadmill_config
  int autoO2Cal = 1;           // refresh O2 (20 s) and CO2 (35 s) cal at boot if ambient
  // Anti-condensation heater (PCB D2): keeps the chamber RH under heaterRh
  int heaterMaxPct = 50;       // 0 = off, hardware limit 50 %
  double heaterRh = 80.0;
  // Network (optional: the Pi link is USB serial)
  int wifiEnabled = 2;          // 0 off, 1 on, 2 auto (on if the Pi is silent)
  String ssid, pass;
  String apPass = "vo2max-diy";
  String piHost = "eddypi";
  int udpPort = 5007;
};

extern Settings S;

void settingsLoad();
void settingsSave();
// Returns false if the key is unknown or the value out of range.
bool settingsSet(const String& key, const String& value);
String settingsGet(const String& key);  // "" if unknown
bool settingsKnown(const String& key);
void settingsDump(Print& out);          // one [CONFIG] line per key
void settingsJson(String& out);         // for the web page
