#pragma once
#include <FS.h>
#include <functional>
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };
class WebServer {
 public:
  WebServer(int) {}
  void on(const char*, HTTPMethod, std::function<void()>) {}
  void onNotFound(std::function<void()>) {}
  void begin() {}
  void handleClient() {}
  String arg(const char*) { return String(); }
  void send(int, const char*, const String&) {}
  void send_P(int, const char*, const char*) {}
  void sendHeader(const String&, const String&) {}
  size_t streamFile(File&, const String&) { return 0; }
};
