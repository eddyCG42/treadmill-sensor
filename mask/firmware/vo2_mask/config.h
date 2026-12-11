// config.h — compile-time constants for the VO2 mask firmware
#pragma once

#define FW_VERSION "mask-v0.1"

// ---- Board: Seeed XIAO ESP32-S3 ----
// Arduino IDE: board "XIAO_ESP32S3", USB CDC On Boot: Enabled,
// Partition scheme: "8M with spiffs (3MB APP/1.5MB SPIFFS)" (LittleFS uses it).
#define PIN_SDA 5        // D4
#define PIN_SCL 6        // D5
#define PIN_LED 21       // user LED (active low on XIAO ESP32-S3)
#define PIN_ADS_RDY 4    // D3, ADS1115 ALERT/RDY (wired, unused: ADC runs continuous)
#define PIN_HEATER 3     // D2, anti-condensation heater MOSFET, active high
#define HEATER_PWM_HZ 1000
#define HEATER_MAX_PCT 50  // 2 x 100 ohm on 5 V: hardware limit 50 %
#define I2C_HZ 100000    // 100 kHz: robust over the cable to the chamber

// ---- I2C addresses ----
#define ADDR_SDP810 0x25
#define ADDR_ADS1115 0x48
#define ADDR_BME280 0x76   // 0x77 tried automatically
#define ADDR_STC31 0x29
#define ADDR_SHT40 0x44   // SHT40-AD1B on the sensor PCB
#define ADDR_SHTC3 0x70   // older SHTC3 option, used if no SHT40

// ---- Timing ----
#define FLOW_PERIOD_MS 10        // SDP810 read, 100 Hz
#define O2_PERIOD_MS 100         // ADS1115 read, 10 Hz (ADC runs at 128 SPS)
#define ENV_PERIOD_MS 1000       // BME280 / SHT40 / STC31 cycle
#define STC31_MEAS_MS 120        // low-cross-sensitivity mode: 110 ms typical
#define SHT_MEAS_MS 15           // SHT40 high precision 8.3 ms, SHTC3 12 ms

// ---- Sensor limits ----
#define SDP_SAT_PA 495.0         // SDP810-500Pa clips at +/-500 Pa
#define O2_MV_MIN_AIR 6.0        // below this in air the cell is worn out
#define O2_MV_MAX_AIR 16.0

// ---- Output ----
#define SERIAL_BAUD 115200       // USB CDC ignores it, kept for clarity
#define UDP_PORT_DEFAULT 5007    // Pi listens here (optional Wi-Fi path)
#define UDP_CMD_PORT 5008        // mask listens for commands here
#define SESSION_IDLE_STOP_S 120  // auto-stop recording after 2 min without breaths
#define SESSION_AUTO_START_BREATHS 10
#define LOG_MIN_FREE_BYTES 200000
