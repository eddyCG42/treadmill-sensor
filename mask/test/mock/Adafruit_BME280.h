#pragma once
#include <Wire.h>
class Adafruit_BME280 {
 public:
  enum sensor_mode { MODE_NORMAL };
  enum sensor_sampling { SAMPLING_X1, SAMPLING_X2, SAMPLING_X16 };
  enum sensor_filter { FILTER_X4 };
  enum standby_duration { STANDBY_MS_125 };
  bool begin(uint8_t, TwoWire*) { return true; }
  void setSampling(sensor_mode, sensor_sampling, sensor_sampling, sensor_sampling, sensor_filter, standby_duration) {}
  float readPressure() { return 101325; }
  float readTemperature() { return 22; }
  float readHumidity() { return 50; }
};
