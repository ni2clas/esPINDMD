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

#include <ctime>
#include <functional>
#include <string>

/**
 * Formats of the time and the date shown on the matrix, in the syntax of
 * strftime, e.g. "%H:%M". Only a subset of it is accepted, plus the "-"
 * flag of Linux and Home Assistant, which leaves out the leading zero of
 * a number, e.g. "%-I:%M" for 9:41.
 */
namespace application::clock::time_format {

constexpr const char* DEFAULT_TIME = "%H:%M";
constexpr const char* DEFAULT_DATE = "%d.%b.%Y";
// Longest format and longest text it may produce, a longer text doesn't
// fit a matrix anyway
constexpr size_t MAX_FORMAT_LENGTH = 31;
constexpr size_t MAX_TEXT_LENGTH = 32;

// Checks a format, the validation of its setting
bool valid(const std::string& format, std::string& error);

// The time formatted, the format is expected to be valid
String apply(const char* format, const struct tm& time);

// The widest text the format may produce, used for picking the size of
// the font so it doesn't change with the time: each number at its widest
// (all of its digits, e.g. two for the hour of %-I), the widest name of a
// month or a day and the wider one of AM and PM, measured by width
String widest(const char* format,
              const std::function<int16_t(const String&)>& width);

// Copies of the formats of the settings, read by the renderer while the
// system task may change the settings
std::string time();
std::string date();
// Copies the formats of the settings, called after they changed
void select();

}  // namespace application::clock::time_format
