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
SemaphoreHandle_t xSemaphoreCreateMutex() { return nullptr; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return 1; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t) { return 1; }
QueueHandle_t xQueueCreate(unsigned, unsigned) { return nullptr; }
BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t) { return 1; }
BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t) { return 0; }
TickType_t xTaskGetTickCount() { return 0; }
void vTaskDelayUntil(TickType_t*, TickType_t) {}
BaseType_t xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t, void*, unsigned, void*, int) { return 1; }
int main() { extern void setup(); extern void loop(); setup(); loop(); return 0; }
