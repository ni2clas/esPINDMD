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
#include <Wire.h>

namespace bus::i2c {

#ifdef ESPINDMD_BOARD_WAVESHARE_RGB_MATRIX
// GPIO header of the Waveshare ESP32-S3-RGB-Matrix, the only connector for
// external I2C devices: GND, 3V3, GPIO46 and GPIO45 from pin 4 down, the
// order of a STEMMA QT / Qwiic cable
inline int8_t pins_sda = 46;
inline int8_t pins_scl = 45;
// Onboard I2C bus of its PCF85063 real time clock and its other onboard
// parts, without a connector. GPIO47 and GPIO48 run at 1.8V on its module,
// the board shifts them to 3.3V.
constexpr int8_t INTERNAL_SDA = 47;
constexpr int8_t INTERNAL_SCL = 48;
#else
// Defaults to the I2C pins of the board, which are the pins of the
// STEMMA QT / Qwiic connector on the supported boards
inline int8_t pins_sda = SDA;
inline int8_t pins_scl = SCL;
// No onboard I2C bus of its own
constexpr int8_t INTERNAL_SDA = -1;
constexpr int8_t INTERNAL_SCL = -1;
#endif

constexpr uint32_t FREQUENCY = 100000;

// Titles of the problems of the buses shown in the web interface
constexpr const char* PROBLEM = "I2C";
constexpr const char* INTERNAL_PROBLEM = "Onboard I2C";

/**
 * An I2C bus: the external one of the STEMMA QT / Qwiic port with the
 * configured pins, for the light sensor and a DS3231, and on some boards
 * an onboard one with fixed pins, e.g. for their own real time clock
 */
class I2c {
 private:
  TwoWire& _wire;
  const char* _name;
  const char* _problem;
  bool _started = false;

 public:
  I2c(TwoWire& wire, const char* name, const char* problem);
  bool begin(int8_t sda, int8_t scl);
  void end();
  bool started() const;
  // Name for the log, e.g. "external"
  const char* name() const;
  TwoWire& wire();
  // Writes the given bytes starting at the register
  bool writeRegisters(uint8_t address, uint8_t reg, const uint8_t* data,
                      size_t length);
  // Reads the given number of bytes starting at the register
  bool readRegisters(uint8_t address, uint8_t reg, uint8_t* data,
                     size_t length);
};

// Bus of the STEMMA QT / Qwiic port, pins_sda and pins_scl
I2c& external();
// Onboard bus of the board, nullptr if it has none
I2c* internal();

}  // namespace bus::i2c
