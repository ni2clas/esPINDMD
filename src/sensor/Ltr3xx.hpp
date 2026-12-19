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

namespace ltr3xx {
constexpr uint8_t ADDRESS = 0x29;
// Registers, see the datasheets of the LTR-303ALS-01 and LTR-329ALS-01
constexpr uint8_t REG_ALS_CONTR = 0x80;
constexpr uint8_t REG_ALS_MEAS_RATE = 0x85;
constexpr uint8_t REG_PART_ID = 0x86;
constexpr uint8_t REG_MANUFAC_ID = 0x87;
// Channel 1 (infrared) low and high byte, then channel 0 (visible and
// infrared), read together in this order
constexpr uint8_t REG_ALS_DATA_CH1_0 = 0x88;
constexpr uint8_t REG_ALS_STATUS = 0x8C;
// Only the LTR-303 has the interrupt pin and this register
constexpr uint8_t REG_INTERRUPT = 0x8F;
// Both share the part id and the manufacturer id
constexpr uint8_t PART_ID = 0xA0;
constexpr uint8_t MANUFAC_ID = 0x05;
constexpr uint8_t INTERRUPT_DEFAULT = 0x08;
constexpr uint8_t CONTR_ACTIVE = 0x01;
constexpr uint8_t CONTR_GAIN_SHIFT = 2;
// Integration time 100 ms (000), a new measurement every 200 ms (010)
constexpr uint8_t MEAS_RATE = 0x02;
constexpr float INTEGRATION_TIME_MS = 100.0f;
// Set if the data is invalid, e.g. saturated
constexpr uint8_t STATUS_INVALID = 0x80;
// Gain of the measurement the data comes from
constexpr uint8_t STATUS_GAIN_SHIFT = 4;
constexpr uint8_t STATUS_GAIN_MASK = 0x07;
// Set until the data of a new measurement is read
constexpr uint8_t STATUS_NEW_DATA = 0x04;

/**
 * Gain setting and the factor it amplifies the light by
 */
struct Gain {
  uint8_t code;
  uint8_t factor;
};
// 1X measures from 1 to 64k lux, 96X from 0.01 to 600 lux
constexpr Gain GAINS[] = {{0, 1}, {1, 2}, {2, 4}, {3, 8}, {6, 48}, {7, 96}};
constexpr size_t GAIN_COUNT = sizeof(GAINS) / sizeof(GAINS[0]);
// Gain used at the start, 0.125 to 8k lux, which suits most rooms
constexpr size_t START_GAIN = 3;
// The gain is lowered from this count on, the channels end at 65535
constexpr uint16_t HIGH_COUNT = 60000;
// The gain is raised below this count to get a finer resolution. A gain
// step is at most 6x, so a raised gain stays below HIGH_COUNT.
constexpr uint16_t LOW_COUNT = 1000;
}  // namespace ltr3xx

/**
 * LTR-303 or LTR-329 ambient light sensor, e.g. the Adafruit LTR-303 or
 * LTR-329, measuring from 0.01 up to 64k lux. The gain is adjusted
 * automatically to cover the whole range.
 */
class Ltr3xx : public LightSensor {
 private:
  const char* _name = "LTR-329";
  size_t _gain = ltr3xx::START_GAIN;

  bool writeRegister(uint8_t reg, uint8_t value);
  bool readRegister(uint8_t reg, uint8_t& value);
  bool applyGain();

 protected:
  bool identify() override;
  bool configure() override;
  Reading read(float& lux) override;

 public:
  using LightSensor::LightSensor;
  const char* name() const override;
  uint8_t address() const override;
};

}  // namespace sensor::light
