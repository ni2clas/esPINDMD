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

#include "Matrix.hpp"

#include <driver/gpio.h>

#include "application/Clock.hpp"
#include "controller/Problems.hpp"
#include "display/Hub75Panel.hpp"
#include "display/Logo.hpp"
#include "display/Sm16380Panel.hpp"
#include "storage/FlashGuard.hpp"
#include "storage/Settings.hpp"

namespace display::matrix {

namespace {

/**
 * Stands in for a driver that failed to start, drawing is discarded
 */
class NullPanel : public Panel, public Adafruit_GFX {
 public:
  NullPanel(int16_t width, int16_t height) : Adafruit_GFX(width, height) {}
  bool begin(const PanelConfig &) override { return true; }
  const char *name() const override { return "none"; }
  Adafruit_GFX &gfx() override { return *this; }
  void clear() override {}
  void setBrightness(uint8_t) override {}
  void drawPixel(int16_t, int16_t, uint16_t) override {}
};

Adafruit_GFX &gfx() { return panel->gfx(); }

uint16_t color565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

/**
 * Guards the panel against being replaced while a flash write holds it,
 * the flash hooks are invoked by other tasks without the matrix lock
 */
controller::RecursiveMutex &flashMutex() {
  static controller::RecursiveMutex mutex;
  return mutex;
}

void holdFlash() {
  flashMutex().lock();
  if (panel) panel->flashHold();
}

void releaseFlash() {
  if (panel) panel->flashRelease();
  flashMutex().unlock();
}

// Pins of the running driver, released when it is replaced
PanelConfig active_config = {};

/**
 * Function used to disconnect the pins of the previous driver from the
 * LCD peripheral. They become inputs with a pull-up, which keeps OE high
 * and the LEDs off.
 */
void releasePins(const PanelConfig &config) {
  const int8_t pins[] = {config.r1, config.g1,  config.b1, config.r2, config.g2,
                         config.b2, config.a,   config.b,  config.c,  config.d,
                         config.e,  config.lat, config.oe, config.clk};
  for (int8_t pin : pins) {
    if (pin >= 0) gpio_reset_pin(static_cast<gpio_num_t>(pin));
  }
}

std::unique_ptr<Panel> createPanel() {
  if (driver == DRIVER_SM16380) {
    return std::make_unique<Sm16380Panel>(panel_width, panel_height);
  }
  return std::make_unique<Hub75Panel>();
}

}  // namespace

void Matrix::begin() {
  Lock lock;
  // The renderer may have drawn only part of a picture, e.g. a GIF frame
  // that only updates what changed
  generation++;
  if (panel) {
    Serial.println("Matrix: Restarting the matrix component...");
    panel->clear();
    panel->setBrightness(0);
    panel->show();
    controller::ScopedLock flash_lock(flashMutex());
    panel.reset();
    releasePins(active_config);
  } else {
    Serial.println("Matrix: Initializing the matrix component...");
  }

  panel_width = panel_res_x * panel_count_x;
  panel_height = panel_res_y * panel_count_y;
  panel_chain = panel_count_x * panel_count_y;

  PanelConfig config = {panel_res_x, panel_res_y, panel_count_x, panel_count_y,
                        pins_r1,     pins_g1,     pins_b1,       pins_r2,
                        pins_g2,     pins_b2,     pins_a,        pins_b,
                        pins_c,      pins_d,      pins_e,        pins_lat,
                        pins_oe,     pins_clk};
  config.scan = sm16380_scan;
  config.shift_rows = sm16380_shift_rows;
  config.swap_halves = sm16380_swap_halves;
  config.lanes = sm16380_lanes.c_str();
  config.row_shift = sm16380_row_shift;
  config.row_b = sm16380_row_b.c_str();
  config.row_a_inverted = sm16380_row_a_inverted;
  config.seamless = sm16380_seamless;
  config.registers = sm16380_registers.c_str();
  config.reverse_chain = sm16380_reverse_chain;
  // A pin used twice, e.g. by the SD card, would be taken over by the
  // driver, so the SD card stops working and the pins can't be fixed in the
  // configuration file anymore
  std::string pin_error;
  if (!storage::settings::pinsFree("display/matrix/pins/", pin_error)) {
    controller::problems::report(
        PROBLEM,
        "Not started, %s. Change the pins or run the action pins/reset",
        pin_error.c_str());
    panel = std::make_unique<NullPanel>(panel_width, panel_height);
    // Nothing to release on the next restart, the pins belong to others
    active_config = {0,  0,  0,  0,  -1, -1, -1, -1, -1,
                     -1, -1, -1, -1, -1, -1, -1, -1, -1};
    return;
  }
  // Writes to the internal flash pause the PSRAM, which some drivers
  // stream the picture from
  storage::flash::hooks.hold = holdFlash;
  storage::flash::hooks.release = releaseFlash;
  controller::ScopedLock flash_lock(flashMutex());
  active_config = config;
  panel = createPanel();
  // Reported again by the driver if the new settings don't work either
  controller::problems::clear(PROBLEM);
  if (!panel->begin(config)) {
    // The driver tells why if it knows, e.g. an unsupported panel size
    if (!controller::problems::active(PROBLEM)) {
      controller::problems::report(
          PROBLEM,
          "Failed to start the %s driver, check its pins and the size and "
          "number of panels",
          panel->name());
    }
    Serial.println("Matrix: Nothing is shown until the settings are fixed");
    panel = std::make_unique<NullPanel>(panel_width, panel_height);
    return;
  }
  panel->setBrightness(power ? outputBrightness() : 0);
  panel->clear();
  panel->show();
  // Shows the new settings right away
  if (_test_pattern && power) printTestPattern();
  Serial.printf(
      "Matrix: Initialized the matrix component using the %s "
      "driver!\r\n",
      panel->name());
}

void Matrix::clearScreen() {
  Lock lock;
  panel->clear();
  panel->show();
}

void Matrix::show() {
  Lock lock;
  panel->show();
}

uint32_t Matrix::showMs() {
  Lock lock;
  return panel->showMs();
}

controller::RecursiveMutex &Matrix::mutex() {
  static controller::RecursiveMutex matrix_mutex;
  return matrix_mutex;
}

/**
 * Sets the brightness (0-255), only applied to the panel while it is on
 */
void Matrix::setBrightness(uint8_t value) {
  Lock lock;
  brightness = value;
  if (power) panel->setBrightness(outputBrightness());
}

/**
 * Sets the ambient light level used for dimming, 255 uses the brightness
 * without dimming
 */
void Matrix::setAmbientLevel(uint8_t level) {
  Lock lock;
  uint8_t before = outputBrightness();
  _ambient_level = level;
  // Changing the brightness rewrites the picture, so skip it if possible
  if (power && outputBrightness() != before) {
    panel->setBrightness(outputBrightness());
  }
}

/**
 * Function used to get the brightness for the panel, scaled between the
 * minimum and the configured brightness by the ambient light level
 */
uint8_t Matrix::outputBrightness() {
  if (!dimming_enable) return brightness;
  uint8_t low = std::min(dimming_min, brightness);
  return low + (brightness - low) * _ambient_level / 255;
}

/**
 * Turns the panel on or off, the brightness is kept for turning it back on
 */
void Matrix::setPower(bool on) {
  Lock lock;
  power = on;
  if (power) {
    panel->setBrightness(outputBrightness());
    // Turning the matrix off cleared it
    if (_test_pattern) printTestPattern();
  } else {
    panel->clear();
    panel->setBrightness(0);
    panel->show();
  }
}

bool Matrix::isOn() { return power; }

void Matrix::setTestPattern(bool on) {
  Lock lock;
  _test_pattern = on;
  if (!power) return;
  if (on) {
    printTestPattern();
  } else {
    // The renderer draws the next screen
    panel->clear();
    panel->show();
  }
}

bool Matrix::testPattern() { return _test_pattern; }

int8_t Matrix::prepareDeepSleep() {
  Lock lock;
  if (panel) {
    panel->clear();
    panel->setBrightness(0);
    panel->stop();
  }
  if (pins_oe < 0) return -1;
  // OE is active low, high keeps the LEDs off even with floating data pins
  pinMode(pins_oe, OUTPUT);
  digitalWrite(pins_oe, HIGH);
  return pins_oe;
}

void Matrix::setCenteredCursorPosition(const String &text) {
  int16_t x, y;
  int16_t x1, y1;
  uint16_t w, h;

  gfx().getTextBounds(text, 0, 0, &x1, &y1, &w, &h);

  // The bounds start x1/y1 away from the cursor, e.g. the space left of the
  // first glyph of the FreeMono fonts, so the visible text gets centered
  x = (static_cast<int16_t>(panel_width) - static_cast<int16_t>(w)) / 2 - x1;
  y = (static_cast<int16_t>(panel_height) - static_cast<int16_t>(h)) / 2 - y1;
  gfx().setCursor(x, y);
}

/**
 * Shows the logo centered on the matrix, cut off on smaller matrices
 */
void Matrix::printLogo() {
  Lock lock;
  int16_t x = (static_cast<int16_t>(panel_width) - logo::WIDTH) / 2;
  int16_t y = (static_cast<int16_t>(panel_height) - logo::HEIGHT) / 2;
  panel->clear();
  // One layer per colour, the rest of the screen stays black
  gfx().drawBitmap(x, y, logo::WHITE_LAYER.data(), logo::WIDTH, logo::HEIGHT,
                   logo::WHITE);
  gfx().drawBitmap(x, y, logo::RED_LAYER.data(), logo::WIDTH, logo::HEIGHT,
                   logo::RED);
  panel->show();
}

/**
 * Shows the progress of a firmware update as text and progress bar
 */
void Matrix::printUpdateProgress(uint8_t percent) {
  Lock lock;
  uint16_t colour = textColour();
  String text = "Updating " + String(percent) + "%";

  panel->clear();
  gfx().setFont(nullptr);
  gfx().setTextSize(1);
  gfx().setTextColor(colour);
  int16_t x1, y1;
  uint16_t w, h;
  gfx().getTextBounds(text, 0, 0, &x1, &y1, &w, &h);
  gfx().setCursor((panel_width - w) / 2 - x1, panel_height / 2 - h - 1);
  gfx().print(text);

  // Progress bar below the text
  int16_t bar_x = 4;
  int16_t bar_y = panel_height / 2 + 2;
  int16_t bar_w = panel_width - 2 * bar_x;
  gfx().drawRect(bar_x, bar_y, bar_w, 6, colour);
  gfx().fillRect(bar_x + 1, bar_y + 1, (bar_w - 2) * percent / 100, 4, colour);
  panel->show();
}

/**
 * Shows up to four lines of text in the small default font, each line is
 * centered horizontally and the block is centered vertically
 */
void Matrix::printLines(std::initializer_list<String> lines) {
  Lock lock;
  // Height of the default font
  constexpr int16_t LINE_HEIGHT = 8;

  panel->clear();
  gfx().setFont(nullptr);
  gfx().setTextSize(1);
  gfx().setTextWrap(false);
  gfx().setTextColor(textColour());

  int16_t y =
      (panel_height - static_cast<int16_t>(lines.size()) * LINE_HEIGHT) / 2;
  for (const String &line : lines) {
    int16_t x1, y1;
    uint16_t w, h;
    gfx().getTextBounds(line, 0, 0, &x1, &y1, &w, &h);
    // Lines that are too wide start at the left edge and get cut off
    int16_t x = w < panel_width ? (panel_width - w) / 2 - x1 : 0;
    gfx().setCursor(x, y);
    gfx().print(line);
    y += LINE_HEIGHT;
  }
  panel->show();
}

void Matrix::printTestPattern() {
  Lock lock;
  // Bands of 8 rows, each in its own colour and with its number (0 at the
  // top), so dark rows can be named exactly, e.g. one row driver chip of
  // 8 rows. The number repeats every 32 columns.
  constexpr int16_t BAND = 8;
  constexpr int16_t LABEL_SPACING = 32;
  const uint16_t colours[] = {
      color565(255, 0, 0),   color565(0, 255, 0),     color565(0, 0, 255),
      color565(255, 255, 0), color565(0, 255, 255),   color565(255, 0, 255),
      color565(255, 128, 0), color565(255, 255, 255),
  };
  constexpr int16_t COLOURS = sizeof(colours) / sizeof(colours[0]);
  panel->clear();
  for (int16_t band = 0; band * BAND < panel_height; band++) {
    gfx().fillRect(0, band * BAND, panel_width, BAND, colours[band % COLOURS]);
  }
  // Column chip boundaries every 16 columns
  for (int16_t x = 0; x < panel_width; x += 16) {
    gfx().drawFastVLine(x, 0, panel_height, 0);
  }
  gfx().setFont(nullptr);
  gfx().setTextSize(1);
  gfx().setTextColor(0);
  for (int16_t band = 0; band * BAND < panel_height; band++) {
    for (int16_t x = 0; x < panel_width; x += LABEL_SPACING) {
      gfx().setCursor(x + 4, band * BAND);
      gfx().print(band);
    }
  }
  panel->show();
}

void Matrix::drawPixel(int16_t x, int16_t y, uint16_t colour) {
  gfx().drawPixel(x, y, colour);
}

/**
 * Colour used for all text, configured by the clock colour
 */
uint16_t Matrix::textColour() {
  return color565(application::clock::colour_r, application::clock::colour_g,
                  application::clock::colour_b);
}

/**
 * Shows a single text centered on the matrix using the given font
 */
void Matrix::printCentered(const String &text, const GFXfont *font) {
  panel->clear();
  gfx().setFont(font);
  gfx().setTextSize(1);
  gfx().setTextColor(textColour());
  setCenteredCursorPosition(text);
  gfx().print(text);
  panel->show();
}

void Matrix::printClock(const String &time) {
  Lock lock;
  printCentered(time, &FreeMonoBold18pt7b);
}

void Matrix::printDate(const String &date) {
  Lock lock;
  printCentered(date, &FreeMonoBold9pt7b);
}

/**
 * Callback of the AnimatedGIF library drawing a single line of a frame
 */
void Matrix::drawGif(GIFDRAW *pDraw) {
  int16_t y = pDraw->iY + pDraw->y;
  if (y >= panel_height) return;

  // Clip lines wider than the matrix
  int16_t width = std::min<int16_t>(pDraw->iWidth, panel_width - pDraw->iX);
  uint8_t *pixels = pDraw->pPixels;
  uint16_t *palette = pDraw->pPalette;

  // Restore transparent pixels to the background colour
  if (pDraw->ucDisposalMethod == 2) {
    for (int16_t x = 0; x < width; x++) {
      if (pixels[x] == pDraw->ucTransparent) pixels[x] = pDraw->ucBackground;
    }
    pDraw->ucHasTransparency = 0;
  }

  for (int16_t x = 0; x < width; x++) {
    // Transparent pixels keep the content of the previous frame
    if (pDraw->ucHasTransparency && pixels[x] == pDraw->ucTransparent) {
      continue;
    }
    drawPixel(pDraw->iX + x, y, palette[pixels[x]]);
  }
}

}  // namespace display::matrix
