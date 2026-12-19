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

#include <memory>

#include "bus/I2c.hpp"

namespace sensor::light {

// Use the light sensor if one is connected
inline bool enable = true;
// Ambient light at which the full brightness is used
inline uint16_t full_lux = 300;

constexpr uint32_t READ_INTERVAL_MS = 1000;
// Time between attempts to reach a sensor that stopped responding
constexpr uint32_t RETRY_INTERVAL_MS = 10000;
// Weight of a new reading, smooths out short changes, e.g. shadows
constexpr float SMOOTHING = 0.2f;
// Minimum change of the level before it is applied, avoids flickering
constexpr uint8_t LEVEL_HYSTERESIS = 3;

/**
 * Result of reading a light sensor
 */
enum class Reading {
  OK,
  // The sensor responds but has no usable measurement yet, e.g. right
  // after changing its gain
  PENDING,
  // The sensor doesn't respond
  FAILED,
};

/**
 * An ambient light sensor on the external I2C bus, e.g. connected to the
 * STEMMA QT port. The bus needs to be started beforehand. Provides a level
 * for dimming the matrix, from 0 in the dark up to 255 at full_lux and
 * above.
 */
class LightSensor {
 private:
  // Smoothed ambient light, negative until the first reading
  float _lux = -1;
  uint8_t _level = 255;
  uint32_t _last_attempt = 0;

  uint8_t levelFor(float lux) const;

 protected:
  bus::i2c::I2c& _bus;
  bool _responding = false;

  // Starts continuous measurements, sets _responding. False if the sensor
  // doesn't respond.
  virtual bool configure() = 0;
  virtual Reading read(float& lux) = 0;
  // Checks the identity of a sensor that has an id, before it is configured
  virtual bool identify();

 public:
  explicit LightSensor(bus::i2c::I2c& bus);
  virtual ~LightSensor() = default;
  // Model, e.g. "BH1750"
  virtual const char* name() const = 0;
  virtual uint8_t address() const = 0;
  // Checks if the sensor responds and starts its measurements, without
  // logging
  bool probe();
  bool loop();
  bool responding() const;
  float lux() const;
  uint8_t level() const;
};

/**
 * Function used to search for a light sensor on the bus: a BH1750 at
 * either of its addresses, then a LTR-303 or LTR-329
 *
 * @return nullptr if none was found
 */
std::unique_ptr<LightSensor> find(bus::i2c::I2c& bus);

}  // namespace sensor::light
