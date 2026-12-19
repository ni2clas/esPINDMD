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

#include "sensor/LightSensor.hpp"

namespace sensor::light {

namespace bh1750 {
// 0x23 with ADDR low (default) and 0x5C with ADDR high
constexpr uint8_t ADDRESSES[] = {0x23, 0x5C};
constexpr uint8_t CMD_POWER_ON = 0x01;
// Continuous measurements with a resolution of 1 lux, takes 120 ms each
constexpr uint8_t CMD_CONTINUOUS_HIGH_RES = 0x10;
// Raw values are divided by this factor to get lux, see the datasheet
constexpr float LUX_FACTOR = 1.2f;
}  // namespace bh1750

/**
 * BH1750 ambient light sensor, e.g. the Adafruit BH1750, measuring from 1
 * up to about 54600 lux
 */
class Bh1750 : public LightSensor {
 private:
  uint8_t _address;

  bool command(uint8_t cmd);

 protected:
  bool configure() override;
  Reading read(float& lux) override;

 public:
  Bh1750(bus::i2c::I2c& bus, uint8_t address);
  const char* name() const override;
  uint8_t address() const override;
};

}  // namespace sensor::light
