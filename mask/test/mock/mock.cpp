#include <Arduino.h>
#include <Wire.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <ESPmDNS.h>
HWCDC Serial; EspClass ESP; TwoWire Wire; LittleFSFS LittleFS; WiFiClass WiFi; MDNSResponder MDNS;
uint32_t millis() { return 0; }
void delay(uint32_t) {}
void delayMicroseconds(uint32_t) {}
void pinMode(int, int) {}
void digitalWrite(int, int) {}
bool ledcAttach(uint8_t, uint32_t, uint8_t) { return true; }
bool ledcWrite(uint8_t, uint32_t) { return true; }
SemaphoreHandle_t xSemaphoreCreateMutex() { return nullptr; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return 1; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t) { return 1; }
QueueHandle_t xQueueCreate(unsigned, unsigned) { return nullptr; }
BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t) { return 1; }
BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t) { return 0; }
TickType_t xTaskGetTickCount() { return 0; }
void vTaskDelayUntil(TickType_t*, TickType_t) {}
BaseType_t xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t, void*, unsigned, void*, int) { return 1; }
#include "app.h"
// `vo2_mock json` prints a protocol line built from a realistic snapshot so the
// Pi parser can be checked against it (see Makefile target protocheck).
int main(int argc, char** argv) {
  extern void setup(); extern void loop();
  if (argc > 1 && !strcmp(argv[1], "json")) {
    gLiveMux = xSemaphoreCreateMutex();
    vo2::Aggregator a;
    double ve = 80, vo2 = 3.2, vco2 = 3.0, vi = ve + vo2 - vco2;
    for (int i = 0; i < 40; ++i)
      a.pushSecond(ve / 60, i % 3 ? 1 : 0, (vi * vo2::FIO2_DRY - vo2) / ve,
                   (vco2 + vi * vo2::FICO2_DRY) / ve, 1000);
    Snapshot s;
    s.seq = 7; s.w30 = a.window(30); s.w15 = a.window(15); s.peak.update(s.w30, 1);
    s.leak = 1; strcpy(s.st, "ok");
    String j; snapshotJson(s, j); printf("%s\n", j.c_str());
    s.flags = F_NO_CO2 | F_O2_UNCAL; s.w30.valid = false; strcpy(s.st, "warmup"); strcpy(s.msg, "O2 non calibré : lancer CAL_O2");
    snapshotJson(s, j); printf("%s\n", j.c_str());
    return 0;
  }
  setup(); loop(); return 0;
}
