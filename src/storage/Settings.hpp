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

#include <functional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace storage::settings {

/**
 * Flags describing how a setting is handled
 */
enum Flags : uint8_t {
  NONE = 0,
  // Only takes effect after a reboot
  REBOOT = 1 << 0,
  // Value is not shown, e.g. passwords
  SECRET = 1 << 1,
  // Not shown in the CLI or the web interface
  HIDDEN = 1 << 2,
  // Consumed as soon as it is set and never stored, e.g. a password that is
  // replaced by its hash. Written as null to the configuration, which keeps
  // the current value. An empty value is valid regardless of the minimum
  // length, e.g. to remove a password.
  TRANSIENT = 1 << 3,
  // Only stored in the internal flash and never written to the
  // configuration file on the SD card, e.g. password hashes
  INTERNAL = 1 << 4,
  // Restarts the matrix driver when changed, e.g. its pins
  MATRIX = 1 << 5,
};

using Value = std::variant<bool*, uint8_t*, int8_t*, uint16_t*, std::string*>;

/**
 * A single setting of the device. The path corresponds to the location
 * of the value in the configuration file, e.g. "display/matrix/brightness"
 * is stored as {"display": {"matrix": {"brightness": 90}}}.
 */
struct Setting {
  const char* path;
  Value value;
  // Allowed range for numbers, length for strings (max 0 = unlimited)
  int32_t min;
  int32_t max;
  uint8_t flags;
  const char* description;
  // Transient settings only: where the consumed value is kept, e.g. the
  // hash of a password. The setting counts as set while it is not empty.
  const std::string* stored = nullptr;
  // Transient settings only: replaces the assigned value with its stored
  // form, true if that changed. Invoked after loading the configuration
  // and after changing the setting.
  bool (*consume)() = nullptr;
  // Strings only: additional check of the value, e.g. its format
  bool (*validate)(const std::string& value, std::string& error) = nullptr;
  // The only allowed values, ending with nullptr. Shown as a dropdown in
  // the web interface. Switches have two labels, the one for off first,
  // and keep their value as a bool, e.g. in the configuration file.
  const char* const* options = nullptr;
  // Numbers only: additional check of the value against other settings,
  // e.g. a pin used twice. Not applied when loading the configuration, as
  // the order of the settings in it would matter.
  bool (*validate_number)(const Setting& setting, int32_t value,
                          std::string& error) = nullptr;

  // Name of the setting, the last segment of the path
  const char* name() const;
  bool hasFlag(Flags flag) const;
  // Value formatted for displaying, secrets are masked
  std::string toString() const;
  // Allowed values formatted for displaying, e.g. "0-255" or "32/64"
  std::string range() const;
  // Parses and validates the input, the value is only changed on success
  bool parse(const std::string& input, std::string& error);
  // Checks if a number or the length of a string is within the limits,
  // numbers also have to be one of the options
  bool accepts(int32_t number) const;
  // Whether the setting is a GPIO, e.g. a pin of the matrix
  bool isPin() const;
  // Current value of a number, 0 for texts and switches
  int32_t number() const;
  // Checks if the value is one of the options, true without options
  bool isOption(const std::string& value) const;
};

/**
 * Why a setting can't be changed at the moment, e.g. missing hardware or a
 * setting only used by another driver. The value is kept.
 */
struct Unavailable {
  // nullptr if the setting can be changed
  const char* reason = nullptr;
  // A switch that is on may still be turned off, e.g. a feature whose
  // hardware was removed
  bool can_turn_off = false;

  explicit operator bool() const { return reason != nullptr; }
  // Whether changing the setting to the switch value given is allowed
  bool allows(bool turning_off) const {
    return !reason || (can_turn_off && turning_off);
  }
};

using UnavailableCheck = std::function<Unavailable(const Setting&)>;

/**
 * Another setting a setting only takes effect with, e.g. the options of a
 * driver. Unavailable while the other setting has a different value, which
 * lets the web interface follow changes not saved yet.
 */
struct Dependency {
  // nullptr if the setting doesn't depend on another one
  const char* path = nullptr;
  // Value the other setting needs, compared as text
  const char* value = nullptr;
  // Shown while the other setting has a different value
  const char* reason = nullptr;

  explicit operator bool() const { return path != nullptr; }
  // Whether the other setting currently has the needed value
  bool met() const;
};

using DependencyCheck = std::function<Dependency(const Setting&)>;

// Checks that a GPIO exists and isn't taken by the flash, the PSRAM or the
// USB port. -1 (unused) is accepted.
bool usablePin(int32_t pin, std::string& error);

// Checks the pins of the settings starting with prefix, e.g. the matrix
// pins, against each other and all other pin settings. Loading the
// configuration doesn't check this, as the result depends on the order.
// Returns false with the conflict in error if a pin is used twice or can't
// be used at all.
bool pinsFree(const char* prefix, std::string& error);

// Sets every pin setting (matrix, SD card, I2C) back to the default of the
// board the firmware was built for, the values before the configuration was
// loaded. All of them at once, so they can't conflict with each other.
// Returns true if a pin changed.
bool resetPinsToDefaults();

// Records the current values of all settings as their defaults. Called once
// on boot before the configuration is loaded, as the defaults of texts are
// only set during static initialization, in no defined order.
void captureDefaults();

// Sets every setting back to the default recorded by captureDefaults(),
// e.g. for a factory reset. The configuration has to be saved afterwards.
// Returns false if no defaults were recorded.
bool resetToDefaults();

// Pins changed together, e.g. in one request of the web interface. While
// set, the check for pins used twice compares against the pins as they are
// after these changes instead of the current ones, so two pins can be
// swapped. Changes leading to a pin used twice are left out, they are
// rejected when applied. Cleared by clearPendingPins().
void setPendingPins(std::vector<std::pair<const Setting*, int32_t>> pins);
void clearPendingPins();

// All settings of the device, in the order of the configuration file
extern Setting all[];
extern const size_t count;

}  // namespace storage::settings
