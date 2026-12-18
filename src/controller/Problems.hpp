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

#include <string>
#include <vector>

namespace controller::problems {

// Kept at most, a further problem replaces the oldest one
constexpr size_t MAX_PROBLEMS = 8;
constexpr size_t MAX_MESSAGE_LENGTH = 200;

/**
 * A problem the user should know about, e.g. a driver that failed to start
 * because of the settings. Shown in the web interface until it is cleared.
 */
struct Problem {
  // Part of the device it concerns, e.g. "Matrix"
  std::string title;
  std::string message;
  // millis() when it was first reported, kept while it is reported again
  uint32_t since_ms;
};

/**
 * Logs the message as "<title>: <message>" and records it as a problem,
 * replacing an earlier one with the same title. Safe from any task.
 */
void report(const char* title, const char* format, ...)
    __attribute__((format(printf, 2, 3)));
// Records the problem without logging it, e.g. as it was logged already
void set(const char* title, const std::string& message);
// Removes the problem once it is resolved, e.g. the driver started
void clear(const char* title);
bool active(const char* title);
// Copy of the current problems, oldest first
std::vector<Problem> list();

}  // namespace controller::problems
