// logstore.cpp — LittleFS session logs, oldest deleted when the flash fills up
#include "logstore.h"
#include <FS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include "config.h"

static File f;
static String current;
static uint32_t rowsSinceFlush = 0;

static const char* CSV_HEADER =
    "ms,ve_btps_lmin,vt_l,rf_bpm,feo2,feco2,vo2_mlmin,vco2_mlmin,rer,vo2_mlkgmin,"
    "veq_o2,veq_co2,vo2_15s,p_hpa,gas_t_c,gas_rh,o2_mv,flow_lps,flags";

bool logBegin() { return LittleFS.begin(true); }  // format on first use

size_t logFreeBytes() { return LittleFS.totalBytes() - LittleFS.usedBytes(); }

String logPath(const String& name) {
  if (!name.startsWith("vo2_") || !name.endsWith(".csv") || name.indexOf('/') >= 0) return "";
  return "/" + name;
}

static void deleteOldest() {
  File root = LittleFS.open("/");
  String oldest;
  for (File e = root.openNextFile(); e; e = root.openNextFile()) {
    String n = e.name();
    if (n.startsWith("/")) n = n.substring(1);
    if (logPath(n).length() && n != current && (oldest.isEmpty() || n < oldest)) oldest = n;
  }
  if (oldest.length()) LittleFS.remove("/" + oldest);
}

bool logStart(uint32_t epoch, String& nameOut) {
  logStop();
  for (int i = 0; i < 20 && logFreeBytes() < LOG_MIN_FREE_BYTES; ++i) deleteOldest();
  Preferences p;
  p.begin("vo2log", false);
  uint32_t n = p.getUInt("n", 0) + 1;
  p.putUInt("n", n);
  p.end();
  char buf[32];
  snprintf(buf, sizeof buf, "vo2_%05lu.csv", (unsigned long)n);
  current = buf;
  f = LittleFS.open("/" + current, "w");
  if (!f) { current = ""; return false; }
  f.printf("# VO2 mask %s session %lu epoch_start=%lu\n", FW_VERSION, (unsigned long)n,
           (unsigned long)epoch);
  f.println(CSV_HEADER);
  nameOut = current;
  return true;
}

void logRow(const String& line) {
  if (!f) return;
  f.println(line);
  if (++rowsSinceFlush >= 10) { f.flush(); rowsSinceFlush = 0; }
  if (logFreeBytes() < LOG_MIN_FREE_BYTES / 4) logStop();  // flash full: stop, keep data
}

void logStop() {
  if (f) { f.flush(); f.close(); }
  current = "";
}

bool logActive() { return (bool)f; }
String logCurrent() { return current; }

void logListJson(String& out) {
  out = "[";
  File root = LittleFS.open("/");
  bool first = true;
  for (File e = root.openNextFile(); e; e = root.openNextFile()) {
    String n = e.name();
    if (n.startsWith("/")) n = n.substring(1);
    if (!logPath(n).length()) continue;
    if (!first) out += ',';
    first = false;
    out += "{\"name\":\"" + n + "\",\"size\":" + String((unsigned long)e.size()) + "}";
  }
  out += "]";
}

bool logRemove(const String& name) {
  String p = logPath(name);
  if (!p.length() || name == current) return false;
  return LittleFS.remove(p);
}
