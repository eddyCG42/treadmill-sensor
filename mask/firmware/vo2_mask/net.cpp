// net.cpp — Wi-Fi station / access point, UDP, mDNS and the web server
#include "net.h"
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include "app.h"
#include "config.h"
#include "logstore.h"
#include "settings.h"
#include "web_page.h"

static WebServer server(80);
static WiFiUDP udpOut, udpCmd;
static bool started = false, apOn = false;
static uint32_t staT0 = 0, lastResolve = 0;
static IPAddress piIp;
static bool piIpOk = false;

static void startAp() {
  if (apOn) return;
  WiFi.mode(S.ssid.length() ? WIFI_AP_STA : WIFI_AP);
  String pass = S.apPass.length() >= 8 ? S.apPass : String("vo2max-diy");
  WiFi.softAP("VO2-Mask", pass.c_str());
  apOn = true;
  Serial.printf("[WIFI] access point VO2-Mask, page http://%s/\n", WiFi.softAPIP().toString().c_str());
}

static void sendJson(const String& body) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", body);
}

static void setupRoutes() {
  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html", WEB_PAGE); });
  server.on("/api/live", HTTP_GET, [] {
    Snapshot s;
    xSemaphoreTake(gLiveMux, portMAX_DELAY);
    s = gLive;
    xSemaphoreGive(gLiveMux);
    String js;
    snapshotJson(s, js);
    sendJson(js);
  });
  server.on("/api/cmd", HTTP_ANY, [] {
    StrPrint out;
    processCommand(server.arg("c"), out);
    server.send(200, "text/plain", out.s);
  });
  server.on("/api/settings", HTTP_GET, [] {
    String js;
    settingsJson(js);
    sendJson(js);
  });
  server.on("/api/sessions", HTTP_GET, [] {
    String js;
    logListJson(js);
    sendJson(js);
  });
  server.on("/dl", HTTP_GET, [] {
    String name = server.arg("f");
    String path = logPath(name);
    File f = path.length() ? LittleFS.open(path, "r") : File();
    if (!f) { server.send(404, "text/plain", "not found"); return; }
    server.sendHeader("Content-Disposition", "attachment; filename=" + name);
    server.streamFile(f, "text/csv");
    f.close();
  });
  server.onNotFound([] { server.send(404, "text/plain", "not found"); });
}

static void start() {
  started = true;
  WiFi.persistent(false);
  WiFi.setHostname("vo2mask");
  if (S.ssid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(S.ssid.c_str(), S.pass.c_str());
    staT0 = millis();
    Serial.printf("[WIFI] joining %s\n", S.ssid.c_str());
  } else {
    startAp();
  }
  MDNS.begin("vo2mask");
  MDNS.addService("http", "tcp", 80);
  setupRoutes();
  server.begin();
  udpCmd.begin(UDP_CMD_PORT);
}

void netBegin() {
  if (S.wifiEnabled == 1) start();
}

static void resolvePi() {
  lastResolve = millis();
  IPAddress ip;
  if (ip.fromString(S.piHost)) { piIp = ip; piIpOk = true; return; }
  ip = MDNS.queryHost(S.piHost, 500);
  if (ip != IPAddress((uint32_t)0)) { piIp = ip; piIpOk = true; }
}

void netLoop(uint32_t lastPi) {
  uint32_t now = millis();
  if (!started) {
    bool silent = lastPi == 0 ? now > 60000 : now - lastPi > 60000;
    if (S.wifiEnabled == 2 && silent) start();
    if (!started) return;
  }
  bool sta = WiFi.status() == WL_CONNECTED;
  static bool wasSta = false;
  if (sta && !wasSta) {
    Serial.printf("[WIFI] connected, page http://%s/ or http://vo2mask.local/\n",
                  WiFi.localIP().toString().c_str());
    resolvePi();
  }
  wasSta = sta;
  if (!sta && !apOn && S.ssid.length() && now - staT0 > 20000) startAp();
  if (sta && now - lastResolve > 60000) resolvePi();

  server.handleClient();

  int n = udpCmd.parsePacket();
  if (n > 0) {
    char buf[201];
    int len = udpCmd.read(buf, 200);
    buf[len > 0 ? len : 0] = 0;
    StrPrint out;
    processCommand(String(buf), out);
    udpCmd.beginPacket(udpCmd.remoteIP(), udpCmd.remotePort());
    udpCmd.print(out.s);
    udpCmd.endPacket();
  }
}

void netSend(const String& line) {
  if (!started || WiFi.status() != WL_CONNECTED || !line.startsWith("{")) return;
  IPAddress dst = piIpOk ? piIp : IPAddress(255, 255, 255, 255);
  udpOut.beginPacket(dst, S.udpPort);
  udpOut.print(line);
  udpOut.endPacket();
}

String netInfo() {
  if (!started) return "wifi=off";
  String s = "wifi=";
  if (WiFi.status() == WL_CONNECTED) s += "sta ip=" + WiFi.localIP().toString();
  else s += "sta-down";
  if (apOn) s += " ap=" + WiFi.softAPIP().toString();
  if (piIpOk) s += " pi=" + piIp.toString();
  return s;
}
