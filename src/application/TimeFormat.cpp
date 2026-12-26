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

#include "TimeFormat.hpp"

#include <cstring>
#include <iterator>
#include <mutex>

#include "application/Clock.hpp"

namespace application::clock::time_format {

namespace {

// Conversions with a number, the ones the "-" flag applies to
constexpr const char* NUMBERS = "HIMSdmyY";
// All accepted conversions
constexpr const char* CONVERSIONS = "HIMSdmyYpbBaA%";

const char* const MONTHS_SHORT[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
const char* const MONTHS[] = {"January", "February", "March",     "April",
                              "May",     "June",     "July",      "August",
                              "September", "October", "November", "December"};
const char* const DAYS_SHORT[] = {"Sun", "Mon", "Tue", "Wed",
                                  "Thu", "Fri", "Sat"};
const char* const DAYS[] = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                            "Thursday", "Friday", "Saturday"};
const char* const PERIODS[] = {"AM", "PM"};

std::mutex lock;
std::string selected_time = DEFAULT_TIME;
std::string selected_date = DEFAULT_DATE;

/**
 * A conversion of a format, e.g. "%-I", or a single character of text
 */
struct Token {
  char conversion;  // 0 for text
  bool no_padding;
  char text;
};

/**
 * Splits the format into tokens, false with an error if it isn't valid
 */
template <typename Visitor>
bool parse(const char* format, Visitor visit, std::string* error) {
  for (const char* c = format; *c; c++) {
    if (*c != '%') {
      visit(Token{0, false, *c});
      continue;
    }
    bool no_padding = c[1] == '-';
    if (no_padding) c++;
    char conversion = c[1];
    if (conversion == '\0') {
      if (error) *error = "The format ends with an incomplete %";
      return false;
    }
    if (!strchr(CONVERSIONS, conversion)) {
      if (error) {
        *error = std::string("%") + (no_padding ? "-" : "") + conversion +
                 " is not supported, use %H %I %M %S %p for the time, %d %m "
                 "%y %Y %b %B %a %A for the date and %% for a %";
      }
      return false;
    }
    if (no_padding && !strchr(NUMBERS, conversion)) {
      if (error) {
        *error = std::string("The - flag only works with numbers, not with %") +
                 conversion;
      }
      return false;
    }
    visit(Token{conversion, no_padding, 0});
    c++;
  }
  return true;
}

/**
 * The widest of the names, measured by width, or the longest without it
 */
String widestOf(const char* const* names, size_t count,
                const std::function<int16_t(const String&)>& width) {
  String widest = names[0];
  int16_t widest_width = width ? width(widest) : widest.length();
  for (size_t i = 1; i < count; i++) {
    String name = names[i];
    int16_t name_width = width ? width(name) : name.length();
    if (name_width > widest_width) {
      widest = name;
      widest_width = name_width;
    }
  }
  return widest;
}

}  // namespace

bool valid(const std::string& format, std::string& error) {
  if (format.empty()) {
    error = "The format can't be empty, e.g. %H:%M";
    return false;
  }
  for (char c : format) {
    if (c < 0x20 || c > 0x7E) {
      error = "The format may only contain printable ASCII characters";
      return false;
    }
  }
  if (!parse(format.c_str(), [](const Token&) {}, &error)) return false;
  // Also checks the length of the longest text, e.g. %B %A takes 19
  // characters for September Wednesday
  size_t length = widest(format.c_str(), nullptr).length();
  if (length > MAX_TEXT_LENGTH) {
    error = "The text may be up to " + std::to_string(length) +
            " characters long, at most " + std::to_string(MAX_TEXT_LENGTH) +
            " are supported";
    return false;
  }
  return true;
}

String apply(const char* format, const struct tm& time) {
  String result;
  parse(
      format,
      [&](const Token& token) {
        if (!token.conversion) {
          result += token.text;
          return;
        }
        // The C library doesn't know the - flag, it is applied here
        char conversion[] = {'%', token.conversion, '\0'};
        char buffer[16];
        size_t length = strftime(buffer, sizeof(buffer), conversion, &time);
        buffer[length] = '\0';
        const char* text = buffer;
        if (token.no_padding) {
          while (text[0] == '0' && text[1] != '\0') text++;
        }
        result += text;
      },
      nullptr);
  return result;
}

String widest(const char* format,
              const std::function<int16_t(const String&)>& width) {
  String result;
  parse(
      format,
      [&](const Token& token) {
        switch (token.conversion) {
          case 0:
            result += token.text;
            break;
          case 'Y':
            result += "0000";
            break;
          case 'p':
            result += widestOf(PERIODS, std::size(PERIODS), width);
            break;
          case 'b':
            result += widestOf(MONTHS_SHORT, std::size(MONTHS_SHORT), width);
            break;
          case 'B':
            result += widestOf(MONTHS, std::size(MONTHS), width);
            break;
          case 'a':
            result += widestOf(DAYS_SHORT, std::size(DAYS_SHORT), width);
            break;
          case 'A':
            result += widestOf(DAYS, std::size(DAYS), width);
            break;
          case '%':
            result += '%';
            break;
          default:
            // Two digits, also with the - flag, e.g. 10 o'clock
            result += "00";
        }
      },
      nullptr);
  return result;
}

std::string time() {
  std::lock_guard<std::mutex> guard(lock);
  return selected_time;
}

std::string date() {
  std::lock_guard<std::mutex> guard(lock);
  return selected_date;
}

void select() {
  std::lock_guard<std::mutex> guard(lock);
  selected_time = format_time;
  selected_date = format_date;
}

}  // namespace application::clock::time_format
