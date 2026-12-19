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

#include "Shtc3.hpp"

#include <algorithm>
#include <cmath>

namespace sensor::climate {

using namespace shtc3;

/**
 * Function used to calculate the CRC of a word, polynomial 0x31 with 0xFF
 * as initial value
 */
static uint8_t crc8(const uint8_t* data, size_t length) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; bit++) {
      crc = crc & 0x80 ? (crc << 1) ^ 0x31 : crc << 1;
    }
  }
  return crc;
}

/**
 * Function used to calculate the saturation vapour pressure in hPa using
 * the Magnus formula, see the application note on dew point calculation of
 * Sensirion
 */
static float saturationPressure(float temperature) {
  return 6.112f * expf(17.62f * temperature / (243.12f + temperature));
}

Shtc3::Shtc3(bus::i2c::I2c& bus) : _bus(bus) {}

bool Shtc3::command(uint16_t cmd) {
  TwoWire& wire = _bus.wire();
  wire.beginTransmission(ADDRESS);
  wire.write(cmd >> 8);
  wire.write(cmd & 0xFF);
  return wire.endTransmission() == 0;
}

/**
 * Function used to read words, each followed by its CRC
 *
 * @return false if the sensor doesn't respond or a CRC doesn't match
 */
bool Shtc3::readWords(uint16_t* words, size_t count) {
  TwoWire& wire = _bus.wire();
  size_t length = count * 3;
  if (wire.requestFrom(static_cast<uint16_t>(ADDRESS), length) != length) {
    return false;
  }
  for (size_t i = 0; i < count; i++) {
    uint8_t data[3];
    for (uint8_t& byte : data) byte = wire.read();
    if (crc8(data, 2) != data[2]) return false;
    words[i] = data[0] << 8 | data[1];
  }
  return true;
}

bool Shtc3::probe() {
  if (!command(CMD_WAKEUP)) return false;
  delayMicroseconds(WAKEUP_US);
  uint16_t id;
  bool found =
      command(CMD_READ_ID) && readWords(&id, 1) && (id & ID_MASK) == ID_VALUE;
  if (found) command(CMD_SLEEP);
  _responding = found;
  // The first measurement is started right away
  _last_attempt = millis() - READ_INTERVAL_MS;
  return found;
}

/**
 * Function used to handle a sensor that doesn't respond
 *
 * @return true if it stopped responding just now
 */
bool Shtc3::lost() {
  _measuring = false;
  _temperature = NAN;
  _humidity = NAN;
  if (!_responding) return false;
  Serial.println("Climate: The SHTC3 stopped responding");
  _responding = false;
  return true;
}

/**
 * Function used to measure periodically, first the measurement is started,
 * a later call reads it. Needs to be called frequently.
 *
 * @return true if there is a new reading or the sensor stopped responding
 */
bool Shtc3::loop() {
  if (!_measuring) {
    uint32_t interval = _responding ? READ_INTERVAL_MS : RETRY_INTERVAL_MS;
    if (millis() - _last_attempt < interval) return false;
    _last_attempt = millis();
    if (!command(CMD_WAKEUP)) return lost();
    delayMicroseconds(WAKEUP_US);
    if (!command(CMD_MEASURE)) return lost();
    _measuring = true;
    return false;
  }
  if (millis() - _last_attempt < MEASURE_MS) return false;
  _measuring = false;

  uint16_t words[2];
  bool read = readWords(words, 2);
  command(CMD_SLEEP);
  if (!read) return lost();
  if (!_responding) {
    Serial.println("Climate: The SHTC3 is responding again");
    _responding = true;
  }
  _temperature = -45.0f + 175.0f * words[0] / 65536.0f;
  _humidity = 100.0f * words[1] / 65536.0f;
  return true;
}

const char* Shtc3::name() const { return "SHTC3"; }

uint8_t Shtc3::address() const { return ADDRESS; }

bus::i2c::I2c& Shtc3::bus() const { return _bus; }

bool Shtc3::responding() const {
  return _responding && !std::isnan(_temperature);
}

float Shtc3::temperature() const { return _temperature + offset / 10.0f; }

float Shtc3::humidity() const {
  if (offset == 0 || std::isnan(_humidity)) return _humidity;
  // The amount of water stays the same, warmer air holds more of it
  float humidity = _humidity * saturationPressure(_temperature) /
                   saturationPressure(temperature());
  return std::clamp(humidity, 0.0f, 100.0f);
}

}  // namespace sensor::climate
