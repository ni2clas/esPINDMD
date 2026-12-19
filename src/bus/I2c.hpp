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
// I2C bus of the Waveshare ESP32-S3-RGB-Matrix, behind a level shifter as
// GPIO47 and GPIO48 run at 1.8V on its module. Its onboard sensors use other
// addresses than the light sensor and the real time clock.
inline int8_t pins_sda = 47;
inline int8_t pins_scl = 48;
#else
// Defaults to the I2C pins of the board, which are the pins of the
// STEMMA QT / Qwiic connector on the supported boards
inline int8_t pins_sda = SDA;
inline int8_t pins_scl = SCL;
#endif

constexpr uint32_t FREQUENCY = 100000;

// Title of the problems of the bus shown in the web interface
constexpr const char* PROBLEM = "I2C";

/**
 * The I2C bus of the STEMMA QT / Qwiic connector, shared by all optional
 * I2C devices, e.g. the light sensor and the real time clock. All devices
 * are only accessed from the main loop, so no locking is required.
 */
class I2c {
 public:
  static bool begin();
  static void end();
  // Writes the given bytes starting at the register
  static bool writeRegisters(uint8_t address, uint8_t reg, const uint8_t* data,
                             size_t length);
  // Reads the given number of bytes starting at the register
  static bool readRegisters(uint8_t address, uint8_t reg, uint8_t* data,
                            size_t length);
  // Disallow creating an instance of this object
  I2c() = delete;
};

}  // namespace bus::i2c
