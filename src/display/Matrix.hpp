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

#include <AnimatedGIF.h>

#include <atomic>
#include <memory>
#include <string>

#include "controller/RecursiveMutex.hpp"
#include "display/Fonts.hpp"
#include "display/Panel.hpp"

namespace display::matrix {

// Title of problems of the matrix, e.g. a driver failing to start because
// of its settings, shown in the web interface
constexpr const char* PROBLEM = "Matrix";

constexpr const char* DRIVER_HUB75 = "hub75";
constexpr const char* DRIVER_SM16380 = "sm16380";

// Driver of the column driver chips of the panels, one of the above
inline std::string driver = DRIVER_HUB75;

inline uint8_t panel_res_x = 64;   // horizontal number of pixels per display
inline uint8_t panel_res_y = 32;   // vertical number of pixels per display
inline uint8_t panel_count_x = 2;  // number of displays on the x axis
inline uint8_t panel_count_y = 1;  // Number of displays on the y axis

// SM16380 driver only: scan lines of a panel (32 or 64), whether the row
// driver is a shift register (e.g. SM5368, DP32020) instead of a decoder
// (e.g. SM5166), whether the left and right half of 1/64 scan panels are
// swapped and whether the chain order of the panels is reversed
inline uint8_t sm16380_scan = 32;
inline bool sm16380_shift_rows = false;
inline bool sm16380_swap_halves = false;
// SM16380 driver, 1/64 scan only: which colour lanes drive which columns,
// split (R1 G1 B1 the left, R2 G2 B2 the right half), first or second
// (R1 G1 B1 or R2 G2 B2 the full width)
constexpr const char* LANES_SPLIT = "split";
constexpr const char* LANES_FIRST = "first";
constexpr const char* LANES_SECOND = "second";
inline std::string sm16380_lanes = LANES_SPLIT;
// SM16380 driver: the clock of a row (8-220 of 232) at which the next row
// is selected, and for shift-register row drivers whether B stays low (low),
// is pulsed ahead of the A pulse (pulse), stays high (high) or is high for 2
// clocks with a 1-clock A pulse on the second (short), and whether A
// idles high with low pulses
inline uint8_t sm16380_row_shift = 204;
// Range of the library, sm16380::MIN_ADVANCE_AT and MAX_ADVANCE_AT
constexpr uint8_t ROW_SHIFT_MIN = 8;
constexpr uint8_t ROW_SHIFT_MAX = 220;
constexpr const char* ROW_B_LOW = "low";
constexpr const char* ROW_B_PULSE = "pulse";
constexpr const char* ROW_B_HIGH = "high";
constexpr const char* ROW_B_SHORT = "short";
constexpr const char* ROW_B_LATCH = "latch";
inline std::string sm16380_row_b = ROW_B_LOW;
inline bool sm16380_row_a_inverted = false;
// SM16380 driver: keep the panel scanning while a picture is uploaded
// (seamless), or blank it for each upload, which also resyncs the rows
inline bool sm16380_seamless = true;
// SM16380 driver: register set of the chips, default (1/32 panels), hx6158
// or hx6158h (P2.5 1/64 panels with these row drivers), or uniform (the red
// values of default for all colours, for panels whose green and blue stay
// dark)
constexpr const char* REGISTERS_DEFAULT = "default";
constexpr const char* REGISTERS_HX6158 = "hx6158";
constexpr const char* REGISTERS_HX6158H = "hx6158h";
constexpr const char* REGISTERS_UNIFORM = "uniform";
inline std::string sm16380_registers = REGISTERS_DEFAULT;
inline bool sm16380_reverse_chain = false;

inline uint16_t panel_width = 0;
inline uint16_t panel_height = 0;
inline uint16_t panel_chain = 0;

inline uint8_t brightness = 90;  // 0-255
// Brightness in the dark when a light sensor dims the matrix, the
// brightness above is used in bright light
inline uint8_t dimming_min = 10;
// Dim the matrix based on the light sensor, if one is connected
inline bool dimming_enable = true;
// Read by the renderer and changed by the system task
inline std::atomic<bool> power{true};

// Default pins, they don't conflict with the default pins of the SD card
// and the I2C bus of the board, nor with its flash, PSRAM and USB port
#ifdef ARDUINO_METRO_ESP32S3
inline int8_t pins_r1 = 2;
inline int8_t pins_g1 = 3;
inline int8_t pins_b1 = 4;
inline int8_t pins_r2 = 5;
inline int8_t pins_g2 = 6;
inline int8_t pins_b2 = 7;
inline int8_t pins_a = 14;
inline int8_t pins_b = 15;
inline int8_t pins_c = 16;
inline int8_t pins_d = 17;
inline int8_t pins_e = 18;
inline int8_t pins_lat = 10;
inline int8_t pins_oe = 9;
inline int8_t pins_clk = 8;
#elif defined(ESPINDMD_BOARD_WAVESHARE_RGB_MATRIX)
// HUB75 connector of the Waveshare ESP32-S3-RGB-Matrix
inline int8_t pins_r1 = 4;
inline int8_t pins_g1 = 5;
inline int8_t pins_b1 = 6;
inline int8_t pins_r2 = 7;
inline int8_t pins_g2 = 15;
inline int8_t pins_b2 = 16;
inline int8_t pins_a = 18;
inline int8_t pins_b = 8;
inline int8_t pins_c = 3;
inline int8_t pins_d = 42;
inline int8_t pins_e = 9;
inline int8_t pins_lat = 40;
inline int8_t pins_oe = 2;
inline int8_t pins_clk = 41;
#else
inline int8_t pins_r1 = 4;
inline int8_t pins_g1 = 5;
inline int8_t pins_b1 = 38;
inline int8_t pins_r2 = 40;
inline int8_t pins_g2 = 41;
inline int8_t pins_b2 = 42;
inline int8_t pins_a = 0;
inline int8_t pins_b = 1;
inline int8_t pins_c = 2;
inline int8_t pins_d = 3;
inline int8_t pins_e = -1;
inline int8_t pins_lat = 18;
inline int8_t pins_oe = 16;
inline int8_t pins_clk = 15;
#endif

// Driver of the panels, created by Matrix::begin. Global because of a
// limitation of the AnimatedGIF library.
inline std::unique_ptr<Panel> panel;

class Matrix {
 private:
  // Ambient light level from 0 (dark) to 255 (bright), used for dimming
  static inline uint8_t _ambient_level = 255;

  // Set while the test pattern is shown
  static inline std::atomic<bool> _test_pattern{false};

  static uint8_t outputBrightness();
  // Shows each 64 pixel wide block in its own colour with its number, and
  // black lines every 16 columns and every 16 rows, to find out how the
  // panels are wired
  static void printTestPattern();
  static uint16_t textColour();
  // Sized for the widest text of the format (nullptr for the text itself),
  // digits at most max_height pixels high, 0 for as large as fits
  static void printCentered(const String& text, const char* format,
                            const fonts::Family* family, uint8_t max_height);

 public:
  // The matrix is drawn by the renderer and changed by the system task,
  // e.g. turned off. All public functions lock it, the renderer also locks
  // it while drawing a frame of a GIF using drawGif.
  class Lock : public controller::ScopedLock {
   public:
    Lock() : controller::ScopedLock(mutex()) {}
  };
  static controller::RecursiveMutex& mutex();

  // Starts the driver of the panels using the settings. Called again, it
  // replaces the running driver, e.g. after the settings changed.
  static void begin();
  // Increased by begin(), a renderer drawing a picture in several steps,
  // e.g. a GIF, stops once it changed
  static inline std::atomic<uint32_t> generation{0};
  static void clearScreen();
  static void setBrightness(uint8_t value);
  static void setAmbientLevel(uint8_t level);
  static void setPower(bool on);
  static bool isOn();
  // Blanks the matrix and stops driving it before a deep sleep. Returns the
  // OE pin, which is set to disable the output and has to be held at its
  // level while sleeping, -1 if there is none.
  static int8_t prepareDeepSleep();
  // The time or the date, sized for the widest text of its format, nullptr
  // for the text itself, e.g. "--:--" while the time is unknown
  static void printClock(const String& time, const char* format);
  static void printDate(const String& date, const char* format);
  static void printLogo();
  static void printUpdateProgress(uint8_t percent);
  static void printLines(std::initializer_list<String> lines);
  // Shows a test pattern until it is turned off, also after turning the
  // matrix back on or restarting its driver. The renderer stops meanwhile.
  static void setTestPattern(bool on);
  static bool testPattern();
  static void drawPixel(int16_t x, int16_t y, uint16_t colour);
  static void drawGif(GIFDRAW* pDraw);
  // Shows what was drawn using drawGif, the other functions show their
  // screen themselves
  static void show();
  // How long show() may take to make a picture visible, see Panel::showMs()
  static uint32_t showMs();

  // Disallow creating an instance of this object
  Matrix() = delete;
};

}  // namespace display::matrix
