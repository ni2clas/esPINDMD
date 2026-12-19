/**
 *  Copyright 2025 Niklas Meyer
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *  http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 */

#pragma once

#include <Arduino.h>

#include "bus/I2c.hpp"

namespace sensor::climate {

// Use the onboard temperature and humidity sensor if the board has one
inline bool enable = true;
// Correction of the temperature in tenths of a degree, the board warms up
// the sensor, e.g. -30 for 3 degrees less
inline int8_t offset = 0;

namespace shtc3 {
constexpr uint8_t ADDRESS = 0x70;
// Commands, see the datasheet of the SHTC3
constexpr uint16_t CMD_WAKEUP = 0x3517;
constexpr uint16_t CMD_SLEEP = 0xB098;
constexpr uint16_t CMD_READ_ID = 0xEFC8;
// Normal mode, temperature first, without clock stretching
constexpr uint16_t CMD_MEASURE = 0x7866;
// Bits of the id that identify a SHTC3
constexpr uint16_t ID_MASK = 0x083F;
constexpr uint16_t ID_VALUE = 0x0807;
// Up to 240 us after the wakeup
constexpr uint32_t WAKEUP_US = 240;
// A measurement takes up to 12.1 ms in the normal mode
constexpr uint32_t MEASURE_MS = 13;
constexpr uint32_t READ_INTERVAL_MS = 10000;
// Time between attempts to reach a sensor that stopped responding
constexpr uint32_t RETRY_INTERVAL_MS = 30000;
}  // namespace shtc3

/**
 * SHTC3 temperature and humidity sensor, e.g. the onboard one of the
 * Waveshare ESP32-S3-RGB-Matrix. A measurement is started and read in two
 * steps, so the loop isn't blocked while it runs. The sensor sleeps between
 * the measurements, which keeps it from warming itself up.
 */
class Shtc3 {
 private:
  bus::i2c::I2c& _bus;
  bool _responding = false;
  bool _measuring = false;
  uint32_t _last_attempt = 0;
  // Measured values, without the offset. NAN until the first reading and
  // while the sensor is not responding.
  float _temperature = NAN;
  float _humidity = NAN;

  bool command(uint16_t cmd);
  bool readWords(uint16_t* words, size_t count);
  bool lost();

 public:
  explicit Shtc3(bus::i2c::I2c& bus);
  const char* name() const;
  uint8_t address() const;
  bus::i2c::I2c& bus() const;
  // Checks the id of the sensor, without logging
  bool probe();
  bool loop();
  bool responding() const;
  // With the offset applied, NAN without a reading
  float temperature() const;
  // Relative humidity at the corrected temperature, NAN without a reading
  float humidity() const;
};

}  // namespace sensor::climate
