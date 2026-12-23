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
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include <memory>
#include <vector>

#include "display/Panel.hpp"

namespace display::matrix {

/**
 * Driver for common HUB75 panels with shift register column drivers, e.g.
 * ICN2037, FM6126A or MBI5124.
 *
 * The picture is drawn into a canvas and copied to the panel by show().
 * Drawing directly would flush the cache of the frame buffer in the PSRAM
 * after every pixel, which takes about 80 ms for a 128x32 GIF frame. The
 * copy goes into the second frame buffer, which is shown once complete, so
 * the cache is flushed once and no half drawn picture is shown. Only the
 * pixels that changed since the picture in that frame buffer are copied.
 */
class Hub75Panel : public Panel {
 public:
  bool begin(const PanelConfig& config) override;
  const char* name() const override { return "HUB75"; }

  Adafruit_GFX& gfx() override { return *_canvas; }
  void clear() override { _canvas->fillScreen(0); }
  void setBrightness(uint8_t brightness) override {
    _display->setBrightness8(brightness);
  }
  void show() override;
  uint32_t showMs() const override;
  void stop() override;

 private:
  std::unique_ptr<MatrixPanel_I2S_DMA> _display;
  std::unique_ptr<GFXcanvas16> _canvas;
  // What was drawn into each frame buffer, so show() only draws changes
  std::vector<uint16_t> _written[2];
  // The frame buffer not shown, which show() draws into
  uint8_t _drawing = 0;
};

}  // namespace display::matrix
