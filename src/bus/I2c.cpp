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

I2c::I2c(TwoWire& wire, const char* name, const char* problem)
    : _wire(wire), _name(name), _problem(problem) {}

/**
 * Function used to start the bus on the given pins
 */
bool I2c::begin(int8_t sda, int8_t scl) {
  Serial.printf("I2C: Starting the %s bus on SDA %d and SCL %d\r\n", _name, sda,
                scl);
  if (!_wire.begin(sda, scl, FREQUENCY)) {
    controller::problems::report(
        _problem, "Failed to start the %s bus on SDA %d and SCL %d", _name, sda,
        scl);
    return false;
  }
  _started = true;
  return true;
}

/**
 * Function used to release the pins again, e.g. if no device was found
 */
void I2c::end() {
  if (!_started) return;
  _wire.end();
  _started = false;
}

bool I2c::started() const { return _started; }

const char* I2c::name() const { return _name; }

TwoWire& I2c::wire() { return _wire; }

bool I2c::writeRegisters(uint8_t address, uint8_t reg, const uint8_t* data,
                         size_t length) {
  _wire.beginTransmission(address);
  _wire.write(reg);
  _wire.write(data, length);
  return _wire.endTransmission() == 0;
}

bool I2c::readRegisters(uint8_t address, uint8_t reg, uint8_t* data,
                        size_t length) {
  _wire.beginTransmission(address);
  _wire.write(reg);
  // A repeated start keeps other masters from interfering
  if (_wire.endTransmission(false) != 0) return false;
  if (_wire.requestFrom(static_cast<uint16_t>(address), length) != length) {
    return false;
  }
  for (size_t i = 0; i < length; i++) data[i] = _wire.read();
  return true;
}

I2c& external() {
  static I2c bus(Wire, "external", PROBLEM);
  return bus;
}

I2c* internal() {
  if (INTERNAL_SDA < 0) return nullptr;
  static I2c bus(Wire1, "onboard", INTERNAL_PROBLEM);
  return &bus;
}

}  // namespace bus::i2c
