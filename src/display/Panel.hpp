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

#include <Adafruit_GFX.h>

#include <cstdint>

namespace display::matrix {

/**
 * Pins and arrangement of the panels, taken from the settings
 */
struct PanelConfig {
  uint16_t res_x;
  uint16_t res_y;
  uint8_t count_x;
  uint8_t count_y;
  int8_t r1, g1, b1, r2, g2, b2;
  int8_t a, b, c, d, e;
  int8_t lat, oe, clk;
  // SM16380 driver only, see Matrix.hpp
  uint8_t scan = 32;
  bool shift_rows = false;
  const char* lanes = "split";
  bool swap_halves = false;
  bool reverse_chain = false;
  uint8_t row_shift = 204;
  const char* row_b = "low";
  bool row_a_inverted = false;
  bool seamless = true;
  const char* registers = "default";
};

/**
 * A driver for the LED panels. Everything is drawn using the Adafruit GFX
 * interface, show() makes the drawn picture visible. Drivers drawing
 * directly to the panel ignore show().
 *
 * The Matrix class serializes all calls, drivers don't lock themselves.
 */
class Panel {
 public:
  virtual ~Panel() = default;

  // Starts driving the panels, false if the driver doesn't support them or
  // ran out of memory
  virtual bool begin(const PanelConfig& config) = 0;
  virtual const char* name() const = 0;

  virtual Adafruit_GFX& gfx() = 0;
  virtual void clear() = 0;
  // 0 turns the LEDs off, the picture is kept
  virtual void setBrightness(uint8_t brightness) = 0;
  virtual void show() {}
  // How long show() may take to make a picture visible, e.g. waiting for
  // the refresh of the panel. GIF frames shorter than this can't be shown
  // on time.
  virtual uint32_t showMs() const { return 0; }
  // Stops driving the panel, e.g. before a deep sleep
  virtual void stop() {}

  // Flash writes pause the PSRAM, drivers streaming from it hold off
  // meanwhile. Called from any task.
  virtual void flashHold() {}
  virtual void flashRelease() {}
};

}  // namespace display::matrix
