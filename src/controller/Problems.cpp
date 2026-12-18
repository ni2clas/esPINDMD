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

#include "Problems.hpp"

#include <cstdarg>
#include <mutex>

namespace controller::problems {

namespace {

// Problems are reported by both tasks, e.g. the renderer and the system
std::mutex lock;
std::vector<Problem> problems;

}  // namespace

void report(const char* title, const char* format, ...) {
  char message[MAX_MESSAGE_LENGTH];
  va_list args;
  va_start(args, format);
  vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  Serial.printf("%s: %s\r\n", title, message);
  set(title, message);
}

void set(const char* title, const std::string& message) {
  std::lock_guard<std::mutex> guard(lock);
  for (Problem& problem : problems) {
    if (problem.title != title) continue;
    // Still the same problem, e.g. a failing reconnect, it keeps its age
    problem.message = message.substr(0, MAX_MESSAGE_LENGTH);
    return;
  }
  if (problems.size() >= MAX_PROBLEMS) problems.erase(problems.begin());
  problems.push_back({title, message.substr(0, MAX_MESSAGE_LENGTH), millis()});
}

void clear(const char* title) {
  std::lock_guard<std::mutex> guard(lock);
  for (auto it = problems.begin(); it != problems.end(); ++it) {
    if (it->title != title) continue;
    problems.erase(it);
    return;
  }
}

bool active(const char* title) {
  std::lock_guard<std::mutex> guard(lock);
  for (const Problem& problem : problems) {
    if (problem.title == title) return true;
  }
  return false;
}

std::vector<Problem> list() {
  std::lock_guard<std::mutex> guard(lock);
  return problems;
}

}  // namespace controller::problems
