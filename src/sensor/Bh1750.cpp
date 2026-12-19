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

#include "Bh1750.hpp"

namespace sensor::light {

using namespace bh1750;

Bh1750::Bh1750(bus::i2c::I2c& bus, uint8_t address)
    : LightSensor(bus), _address(address) {}

/**
 * Function used to send a single command byte to the sensor
 */
bool Bh1750::command(uint8_t cmd) {
  TwoWire& wire = _bus.wire();
  wire.beginTransmission(_address);
  wire.write(cmd);
  return wire.endTransmission() == 0;
}

/**
 * Function used to power on the sensor and start continuous measurements
 */
bool Bh1750::configure() {
  _responding = command(CMD_POWER_ON) && command(CMD_CONTINUOUS_HIGH_RES);
  return _responding;
}

Reading Bh1750::read(float& lux) {
  TwoWire& wire = _bus.wire();
  if (wire.requestFrom(_address, static_cast<uint8_t>(2)) != 2) {
    return Reading::FAILED;
  }
  uint16_t raw = wire.read() << 8;
  raw |= wire.read();
  lux = raw / LUX_FACTOR;
  return Reading::OK;
}

const char* Bh1750::name() const { return "BH1750"; }

uint8_t Bh1750::address() const { return _address; }

}  // namespace sensor::light
