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

#include "Sm16380Panel.hpp"

#include <esp_heap_caps.h>

#include <string>

#include "controller/Problems.hpp"
#include "display/Matrix.hpp"

namespace display::matrix {

Sm16380Panel::Sm16380Panel(int16_t width, int16_t height)
    : Adafruit_GFX(width, height) {
  updateLevels();
}

Sm16380Panel::~Sm16380Panel() { heap_caps_free(_frame); }

/**
 * Function used to start the panels. The driver supports up to three
 * 128x64 panels, with 1/32 scan and a row decoder or a shift register row
 * driver, or with 1/64 scan and a shift register row driver.
 */
bool Sm16380Panel::begin(const PanelConfig& config) {
  if (config.res_x != sm16380::PANEL_W || config.res_y != sm16380::PANEL_H) {
    controller::problems::report(
        PROBLEM, "The SM16380 driver only supports %dx%d panels, not %ux%u",
        sm16380::PANEL_W, sm16380::PANEL_H, config.res_x, config.res_y);
    return false;
  }
  if (config.count_x * config.count_y > sm16380::MAX_PANELS) {
    controller::problems::report(
        PROBLEM, "The SM16380 driver supports up to %d panels, not %u",
        sm16380::MAX_PANELS, config.count_x * config.count_y);
    return false;
  }

  size_t pixels = static_cast<size_t>(WIDTH) * HEIGHT;
  _frame = static_cast<uint16_t*>(
      heap_caps_calloc(pixels, sizeof(uint16_t), MALLOC_CAP_SPIRAM));
  if (!_frame) {
    controller::problems::report(
        PROBLEM, "Not enough PSRAM for the SM16380 frame buffer");
    return false;
  }

  SM16380Pins pins = {config.r1, config.g1,  config.b1, config.r2, config.g2,
                      config.b2, config.a,   config.b,  config.c,  config.d,
                      config.e,  config.lat, config.oe, config.clk};
  if (config.scan == 64 && !config.shift_rows) {
    controller::problems::report(
        PROBLEM,
        "1/64 scan needs a shift register row driver, turn on "
        "display/matrix/sm16380/shift_rows");
    return false;
  }
  SM16380Layout layout;
  layout.panelsX = config.count_x;
  layout.panelsY = config.count_y;
  layout.firstShiftIsFar = !config.reverse_chain;
  layout.scan = config.scan;
  layout.rowSelect = config.shift_rows ? sm16380::RowSelect::ShiftRegister
                                       : sm16380::RowSelect::Binary;
  std::string lanes = config.lanes ? config.lanes : LANES_SPLIT;
  layout.lanes = lanes == LANES_FIRST    ? sm16380::Lanes::First
                 : lanes == LANES_SECOND ? sm16380::Lanes::Second
                                         : sm16380::Lanes::Split;
  layout.swapHalves = config.swap_halves;
  layout.advanceAt = config.row_shift;
  std::string row_b = config.row_b ? config.row_b : ROW_B_LOW;
  layout.rowB = row_b == ROW_B_PULSE   ? sm16380::RowB::Pulse
                : row_b == ROW_B_HIGH  ? sm16380::RowB::High
                : row_b == ROW_B_SHORT ? sm16380::RowB::Short
                : row_b == ROW_B_LATCH ? sm16380::RowB::Latch
                                       : sm16380::RowB::Low;
  layout.invertA = config.row_a_inverted;
  std::string registers =
      config.registers ? config.registers : REGISTERS_DEFAULT;
  layout.registers =
      registers == REGISTERS_HX6158    ? sm16380::Registers::Hx6158
      : registers == REGISTERS_HX6158H ? sm16380::Registers::Hx6158H
      : registers == REGISTERS_UNIFORM ? sm16380::Registers::Uniform
                                       : sm16380::Registers::Default;
  _panel.setSeamless(config.seamless);
  if (!_panel.begin(pins, layout)) {
    controller::problems::report(
        PROBLEM, "Failed to start the SM16380 driver, out of memory?");
    return false;
  }
  Serial.printf("Matrix: SM16380 %dx%d, %d panel(s), 1/%u scan, %s row driver",
                _panel.width(), _panel.height(),
                config.count_x * config.count_y, config.scan,
                config.shift_rows ? "shift register" : "decoder");
  if (config.scan == 64) {
    Serial.printf(", lanes %s%s", lanes.c_str(),
                  config.swap_halves ? " (halves swapped)" : "");
  }
  Serial.printf(", row change at %u", config.row_shift);
  if (config.shift_rows) {
    Serial.printf(", A %s, B %s", config.row_a_inverted ? "inverted" : "normal",
                  row_b.c_str());
  }
  Serial.printf(", registers %s, %s uploads, %s chain order\r\n",
                registers.c_str(), config.seamless ? "seamless" : "blanking",
                config.reverse_chain ? "reversed" : "normal");
  return true;
}

void Sm16380Panel::clear() { fillScreen(0); }

void Sm16380Panel::setBrightness(uint8_t brightness) {
  if (brightness == _brightness) return;
  _brightness = brightness;
  updateLevels();
  show();
}

/**
 * Function used to upload the picture, scaled by the brightness
 */
void Sm16380Panel::show() {
  uint16_t* out = _panel.buffer();
  if (!_frame || !out) return;
  size_t pixels = static_cast<size_t>(WIDTH) * HEIGHT;
  for (size_t i = 0; i < pixels; i++) {
    uint16_t c = _frame[i];
    out[i] = _levels5[c >> 11] << 8 | _levels6[(c >> 5) & 0x3f] << 4 |
             _levels5[c & 0x1f];
  }
  _panel.show();
  reportStats();
}

/**
 * Function used to report the first upload and every problem of the driver
 * on the serial console, as the library logs nothing in this build
 */
void Sm16380Panel::reportStats() {
  SM16380Stats stats = _panel.stats();
  if (stats.uploads && !_reported.uploads) {
    Serial.printf(
        "Matrix: SM16380 first picture sent, %u bytes, encoded in %u us\r\n",
        stats.programBytes, stats.encodeUs);
  }
  if (stats.uploads == _reported.uploads && !stats.overflows) {
    Serial.println("Matrix: SM16380 sent no picture, did begin() fail?");
  }
  if (stats.timeouts != _reported.timeouts ||
      stats.restarts != _reported.restarts) {
    Serial.printf(
        "Matrix: SM16380 DMA stalled and restarted (%u timeouts, %u "
        "restarts so far)\r\n",
        stats.timeouts, stats.restarts);
  }
  if (stats.overflows != _reported.overflows) {
    Serial.printf(
        "Matrix: SM16380 picture skipped, its stream didn't fit (%u so "
        "far)\r\n",
        stats.overflows);
  }
  _reported = stats;
}

/**
 * Function used to blank the panel, the chips keep showing the last upload
 * as long as they are clocked
 */
void Sm16380Panel::stop() {
  if (!_frame) return;
  _panel.clear();
  _panel.show();
}

void Sm16380Panel::drawPixel(int16_t x, int16_t y, uint16_t colour) {
  if (!_frame) return;
  // Rotation as done by the other Adafruit_GFX drivers
  switch (getRotation()) {
    case 1:
      std::swap(x, y);
      x = WIDTH - 1 - x;
      break;
    case 2:
      x = WIDTH - 1 - x;
      y = HEIGHT - 1 - y;
      break;
    case 3:
      std::swap(x, y);
      y = HEIGHT - 1 - y;
      break;
  }
  if (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT) return;
  _frame[y * WIDTH + x] = colour;
}

void Sm16380Panel::fillScreen(uint16_t colour) {
  if (!_frame) return;
  size_t pixels = static_cast<size_t>(WIDTH) * HEIGHT;
  for (size_t i = 0; i < pixels; i++) _frame[i] = colour;
}

/**
 * Function used to calculate the 4 bit levels of the RGB565 channel values
 * at the current brightness, rounded to the nearest level
 */
void Sm16380Panel::updateLevels() {
  for (int i = 0; i < 32; i++) {
    uint32_t value = (i * 255 / 31) * _brightness / 255;
    _levels5[i] = std::min<uint32_t>((value * 15 + 127) / 255, 15);
  }
  for (int i = 0; i < 64; i++) {
    uint32_t value = (i * 255 / 63) * _brightness / 255;
    _levels6[i] = std::min<uint32_t>((value * 15 + 127) / 255, 15);
  }
}

}  // namespace display::matrix
