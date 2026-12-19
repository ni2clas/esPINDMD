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

#include "I2c.hpp"

#include "controller/Problems.hpp"

namespace bus::i2c {

/**
 * Function used to start the bus on the configured pins
 */
bool I2c::begin() {
  Serial.printf("I2C: Starting the bus on SDA %d and SCL %d\r\n", pins_sda,
                pins_scl);
  if (!Wire.begin(pins_sda, pins_scl, FREQUENCY)) {
    controller::problems::report(
        PROBLEM, "Failed to start the bus on SDA %d and SCL %d, check the pins",
        pins_sda, pins_scl);
    return false;
  }
  return true;
}

/**
 * Function used to release the pins again, e.g. if no device was found
 */
void I2c::end() { Wire.end(); }

bool I2c::writeRegisters(uint8_t address, uint8_t reg, const uint8_t* data,
                         size_t length) {
  Wire.beginTransmission(address);
  Wire.write(reg);
  Wire.write(data, length);
  return Wire.endTransmission() == 0;
}

bool I2c::readRegisters(uint8_t address, uint8_t reg, uint8_t* data,
                        size_t length) {
  Wire.beginTransmission(address);
  Wire.write(reg);
  // A repeated start keeps other masters from interfering
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<uint16_t>(address), length) != length) {
    return false;
  }
  for (size_t i = 0; i < length; i++) data[i] = Wire.read();
  return true;
}

}  // namespace bus::i2c
