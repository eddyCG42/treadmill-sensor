// Minimal Arduino/ESP32 mock: compile-checks the sketch on a PC (no hardware).
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <algorithm>
#define PROGMEM
#define HIGH 1
#define LOW 0
#define OUTPUT 1
class __FlashStringHelper;
#define F(s) (reinterpret_cast<const __FlashStringHelper*>(s))
template <class T, class L, class H> auto constrain(T x, L lo, H hi) { return x < lo ? lo : (x > hi ? hi : x); }
uint32_t millis();
void delay(uint32_t);
void delayMicroseconds(uint32_t);
void pinMode(int, int);
void digitalWrite(int, int);
class String : public std::string {
 public:
  String() {}
  String(const char* s) : std::string(s ? s : "") {}
  String(const std::string& s) : std::string(s) {}
  String(char c) : std::string(1, c) {}
  String(int v) : std::string(std::to_string(v)) {}
  String(unsigned v) : std::string(std::to_string(v)) {}
  String(long v) : std::string(std::to_string(v)) {}
  String(unsigned long v) : std::string(std::to_string(v)) {}
  String(double v, int d = 2) { char b[64]; snprintf(b, 64, "%.*f", d, v); assign(b); }
  unsigned length() const { return (unsigned)size(); }
  bool isEmpty() const { return empty(); }
  bool startsWith(const String& p) const { return compare(0, p.size(), p) == 0; }
  bool endsWith(const String& p) const { return size() >= p.size() && compare(size() - p.size(), p.size(), p) == 0; }
  int indexOf(char c) const { auto i = find(c); return i == npos ? -1 : (int)i; }
  int indexOf(const String& s) const { auto i = find(s); return i == npos ? -1 : (int)i; }
  String substring(unsigned a) const { return a >= size() ? String() : String(substr(a)); }
  String substring(unsigned a, unsigned b) const { return a >= size() ? String() : String(substr(a, b - a)); }
  void trim() { size_t a = find_first_not_of(" \t\r\n"); size_t b = find_last_not_of(" \t\r\n"); if (a == npos) clear(); else assign(substr(a, b - a + 1)); }
  void toLowerCase() { for (auto& c : *this) c = (char)tolower(c); }
  bool equalsIgnoreCase(const String& o) const { if (size() != o.size()) return false; for (size_t i = 0; i < size(); ++i) if (tolower((*this)[i]) != tolower(o[i])) return false; return true; }
  double toDouble() const { return atof(c_str()); }
  void replace(const String& a, const String& b) { size_t p = 0; while ((p = find(a, p)) != npos) { std::string::replace(p, a.size(), b); p += b.size(); } }
  String& operator+=(const String& o) { append(o); return *this; }
  String& operator+=(const char* o) { append(o); return *this; }
  String& operator+=(char c) { push_back(c); return *this; }
};
inline String operator+(const String& a, const String& b) { String r(a); r.append(b); return r; }
inline String operator+(const String& a, const char* b) { String r(a); r.append(b); return r; }
inline String operator+(const char* a, const String& b) { String r(a); r.append(b); return r; }
inline String operator+(const String& a, char b) { String r(a); r.push_back(b); return r; }
inline String operator+(char a, const String& b) { String r(a); r.append(b); return r; }
inline String operator+(const String& a, unsigned long b) { return a + String(b); }
inline String operator+(const String& a, uint32_t b) { return a + String((unsigned long)b); }
class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  size_t print(const char* s) { size_t n = 0; while (*s) n += write((uint8_t)*s++); return n; }
  size_t print(const String& s) { return print(s.c_str()); }
  size_t println(const char* s = "") { return print(s) + print("\n"); }
  size_t println(const String& s) { return println(s.c_str()); }
  size_t println(const __FlashStringHelper* s) { return println((const char*)s); }
  size_t printf(const char* fmt, ...) __attribute__((format(printf, 2, 3))) { char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, 512, fmt, ap); va_end(ap); return print(b); }
};
class Stream : public Print {
 public:
  virtual int available() { return 0; }
  virtual int read() { return -1; }
};
class HWCDC : public Stream {
 public:
  void begin(unsigned long) {}
  size_t write(uint8_t c) override { return fputc(c, stdout) != EOF; }
  operator bool() const { return true; }
};
extern HWCDC Serial;
struct EspClass { void restart() {} };
extern EspClass ESP;
// FreeRTOS
typedef void* SemaphoreHandle_t;
typedef void* QueueHandle_t;
typedef uint32_t TickType_t;
typedef int BaseType_t;
#define pdTRUE 1
#define portMAX_DELAY 0xffffffff
#define pdMS_TO_TICKS(x) (x)
SemaphoreHandle_t xSemaphoreCreateMutex();
BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t);
BaseType_t xSemaphoreGive(SemaphoreHandle_t);
QueueHandle_t xQueueCreate(unsigned, unsigned);
BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t);
BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t);
TickType_t xTaskGetTickCount();
void vTaskDelayUntil(TickType_t*, TickType_t);
BaseType_t xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t, void*, unsigned, void*, int);
#define ESP_ARDUINO_VERSION_MAJOR 3
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t bits);
bool ledcWrite(uint8_t pin, uint32_t duty);
