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

#include "Ltr3xx.hpp"

namespace sensor::light {

using namespace ltr3xx;

bool Ltr3xx::writeRegister(uint8_t reg, uint8_t value) {
  return _bus.writeRegisters(ADDRESS, reg, &value, 1);
}

bool Ltr3xx::readRegister(uint8_t reg, uint8_t& value) {
  return _bus.readRegisters(ADDRESS, reg, &value, 1);
}

/**
 * Function used to check the ids, other devices use the same address,
 * e.g. the TSL2591. The LTR-303 is told apart by its interrupt register,
 * which the LTR-329 doesn't have.
 */
bool Ltr3xx::identify() {
  uint8_t ids[2];
  if (!_bus.readRegisters(ADDRESS, REG_PART_ID, ids, sizeof(ids))) return false;
  if (ids[0] != PART_ID || ids[1] != MANUFAC_ID) return false;
  uint8_t interrupt;
  if (readRegister(REG_INTERRUPT, interrupt) &&
      interrupt == INTERRUPT_DEFAULT) {
    _name = "LTR-303";
  }
  return true;
}

/**
 * Function used to switch to the active mode with the current gain
 */
bool Ltr3xx::applyGain() {
  uint8_t contr = GAINS[_gain].code << CONTR_GAIN_SHIFT | CONTR_ACTIVE;
  return writeRegister(REG_ALS_CONTR, contr);
}

/**
 * Function used to set the timing and start continuous measurements
 */
bool Ltr3xx::configure() {
  _responding = writeRegister(REG_ALS_MEAS_RATE, MEAS_RATE) && applyGain();
  return _responding;
}

/**
 * Function used to read the latest measurement. The gain is raised or
 * lowered if the light is outside of the range of the current one, the
 * measurement is skipped then, as are measurements taken with the
 * previous gain.
 */
Reading Ltr3xx::read(float& lux) {
  uint8_t status;
  if (!readRegister(REG_ALS_STATUS, status)) return Reading::FAILED;
  // A sensor that lost power is back in the standby mode, no new data is
  // measured then
  if (!(status & STATUS_NEW_DATA)) {
    return configure() ? Reading::PENDING : Reading::FAILED;
  }
  // Measured before the gain was changed, the data is read anyway as that
  // clears the new data flag
  bool previous_gain =
      (status >> STATUS_GAIN_SHIFT & STATUS_GAIN_MASK) != GAINS[_gain].code;

  uint8_t data[4];
  if (!_bus.readRegisters(ADDRESS, REG_ALS_DATA_CH1_0, data, sizeof(data))) {
    return Reading::FAILED;
  }
  if (previous_gain) return Reading::PENDING;
  float ch1 = data[0] | data[1] << 8;
  float ch0 = data[2] | data[3] << 8;

  bool saturated =
      (status & STATUS_INVALID) || ch0 >= HIGH_COUNT || ch1 >= HIGH_COUNT;
  if (saturated && _gain > 0) {
    _gain--;
    return applyGain() ? Reading::PENDING : Reading::FAILED;
  }
  if (!saturated && ch0 < LOW_COUNT && _gain < GAIN_COUNT - 1) {
    _gain++;
    return applyGain() ? Reading::PENDING : Reading::FAILED;
  }

  // Formula from appendix A of the datasheets, the factors depend on the
  // share of infrared light
  float sum = ch0 + ch1;
  float ratio = sum > 0 ? ch1 / sum : 0;
  float raw;
  if (ratio < 0.45f) {
    raw = 1.7743f * ch0 + 1.1059f * ch1;
  } else if (ratio < 0.64f) {
    raw = 4.2785f * ch0 - 1.9548f * ch1;
  } else if (ratio < 0.85f) {
    raw = 0.5926f * ch0 + 0.1185f * ch1;
  } else {
    // Almost only infrared light
    raw = 0;
  }
  lux = raw / GAINS[_gain].factor / (INTEGRATION_TIME_MS / 100.0f);
  return Reading::OK;
}

const char* Ltr3xx::name() const { return _name; }

uint8_t Ltr3xx::address() const { return ADDRESS; }

}  // namespace sensor::light
