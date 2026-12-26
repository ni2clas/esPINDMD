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
#include <gfxfont.h>

#include <atomic>
#include <cstddef>
#include <string>

class Adafruit_GFX;

/**
 * Registry of the fonts built into the firmware. A family comes in several
 * sizes, the largest one the text fits the matrix with is used, so the
 * same setting works on 64 and 128 pixel wide matrices. Screens look up a
 * family by its ID instead of using a font directly, e.g. the clock by its
 * font settings.
 */
namespace display::fonts {

/**
 * One size of a family: a font, drawn with its pixels scaled, e.g. pixel
 * fonts are only built in at their native size
 */
struct Face {
  const GFXfont* font;
  uint8_t scale;
};

struct Family {
  // Stored in the settings and shown as an option, e.g. "mono-bold"
  const char* id;
  // Largest first
  const Face* faces;
  size_t count;
};

// Family used if a setting names an unknown one, the font the clock used
// before the registry
constexpr const char* DEFAULT_FAMILY = "mono-bold";

// IDs of all families, ending with nullptr, the options of the settings
extern const char* const OPTIONS[];

// The family with this ID, the default family if there is none
const Family& find(const std::string& id);

// Sets the font of a face for drawing, without wrapping lines
void apply(Adafruit_GFX& gfx, const Face& face);

// Height of the digits of a face in pixels, the size shown to the user
uint16_t digitHeight(const Face& face);

// The largest face of the family the text fits the area with, with digits
// at most max_height pixels high (0 for no limit). With the format of the
// text, the widest text of the format is measured instead, see
// time_format::widest(), so the size doesn't change with the time. Digits
// are measured as the widest digit of the font. If the limit is below the
// smallest face, the smallest face is used. If even that is too large for
// the area, a tiny fallback font is used, if the text fits with it.
Face fit(Adafruit_GFX& gfx, const Family& family, const String& text,
         uint16_t width, uint16_t height, uint16_t max_height = 0,
         const char* format = nullptr);

// Draws the text centered on the area, in the face picked by fit, and
// returns that face. Used for the matrix as well as for the preview in
// the web interface.
Face drawCentered(Adafruit_GFX& gfx, const Family& family, const String& text,
                  uint16_t width, uint16_t height, uint16_t max_height,
                  uint16_t colour, const char* format = nullptr);
// Whether the face is the tiny fallback font, used if the family is too
// large for the text
bool isFallback(const Face& face);

// Families of the clock, resolved from its settings by select(). Read by
// the renderer while the system task may change the settings.
inline std::atomic<const Family*> clock_time{nullptr};
inline std::atomic<const Family*> clock_date{nullptr};
// Increased by select(), so shown texts get redrawn with the new font or
// size
inline std::atomic<uint32_t> generation{0};

// Looks up the families of the clock settings, called after they or the
// sizes changed
void select();

}  // namespace display::fonts
