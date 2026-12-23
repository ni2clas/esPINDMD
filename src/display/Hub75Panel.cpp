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

#include "Hub75Panel.hpp"

#include <algorithm>

namespace display::matrix {

bool Hub75Panel::begin(const PanelConfig& config) {
  // Only a single row of panels is supported
  HUB75_I2S_CFG mxconfig(config.res_x,                    // module width
                         config.res_y,                    // module height
                         config.count_x * config.count_y  // chain length
  );
  mxconfig.gpio.r1 = config.r1;
  mxconfig.gpio.g1 = config.g1;
  mxconfig.gpio.b1 = config.b1;
  mxconfig.gpio.r2 = config.r2;
  mxconfig.gpio.g2 = config.g2;
  mxconfig.gpio.b2 = config.b2;
  mxconfig.gpio.a = config.a;
  mxconfig.gpio.b = config.b;
  mxconfig.gpio.c = config.c;
  mxconfig.gpio.d = config.d;
  mxconfig.gpio.e = config.e;
  mxconfig.gpio.lat = config.lat;
  mxconfig.gpio.oe = config.oe;
  mxconfig.gpio.clk = config.clk;
  mxconfig.clkphase = false;
  // show() draws into the frame buffer not shown and swaps them
  mxconfig.double_buff = true;
  _canvas = std::make_unique<GFXcanvas16>(
      config.res_x * config.count_x * config.count_y, config.res_y);
  if (!_canvas->getBuffer()) {
    Serial.println("Matrix: Not enough memory for the HUB75 canvas");
    return false;
  }
  _display = std::make_unique<MatrixPanel_I2S_DMA>(mxconfig);
  if (!_display->begin()) return false;
  Serial.printf("Matrix: HUB75 refresh rate %d Hz\r\n",
                _display->calculated_refresh_rate);
  // Both frame buffers start black
  size_t pixels = static_cast<size_t>(_canvas->width()) * _canvas->height();
  for (auto& written : _written) written.assign(pixels, 0);
  _drawing = 0;
  return true;
}

void Hub75Panel::show() {
  const uint16_t* pixels = _canvas->getBuffer();
  std::vector<uint16_t>& written = _written[_drawing];
  int16_t width = _canvas->width();
  int16_t height = _canvas->height();
  // Only the pixels that differ from the picture in this frame buffer, two
  // pictures ago, are drawn. It isn't flushed per pixel, only by the swap.
  size_t i = 0;
  for (int16_t y = 0; y < height; y++) {
    for (int16_t x = 0; x < width; x++, i++) {
      if (written[i] == pixels[i]) continue;
      _display->drawPixel(x, y, pixels[i]);
      written[i] = pixels[i];
    }
  }
  _display->flipDMABuffer();
  _drawing ^= 1;
}

/**
 * The swap waits until the panel shows the new frame buffer: the refresh
 * in progress ends and the new one is complete, up to two refreshes
 */
uint32_t Hub75Panel::showMs() const {
  int rate = _display ? _display->calculated_refresh_rate : 0;
  if (rate <= 0) return 0;
  return (2000 + rate - 1) / rate;
}

void Hub75Panel::stop() {
  // Clears both frame buffers
  _display->stopDMAoutput();
  for (auto& written : _written) std::fill(written.begin(), written.end(), 0);
}

}  // namespace display::matrix
