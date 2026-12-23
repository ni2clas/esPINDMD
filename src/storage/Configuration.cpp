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

#include "Configuration.hpp"

#include <ArduinoJson.h>
#include <Preferences.h>

#include <vector>

#include "Sd.hpp"
#include "Settings.hpp"
#include "controller/Problems.hpp"
#include "storage/FlashGuard.hpp"
#include "update/Ota.hpp"

namespace storage::configuration {

/**
 * Function used to look up the value of a setting in the JSON document,
 * returns a null variant if any part of the path is missing
 */
static JsonVariantConst find(const JsonDocument& doc, const char* path) {
  JsonVariantConst node = doc.as<JsonVariantConst>();
  std::string segment;
  for (const char* c = path;; c++) {
    if (*c == '/' || *c == '\0') {
      node = node[segment];
      segment.clear();
      if (*c == '\0' || node.isNull()) return node;
    } else {
      segment += *c;
    }
  }
}

/**
 * Function used to create the location of a setting in the JSON document,
 * missing objects on the path are created
 */
static JsonVariant create(JsonDocument& doc, const char* path) {
  JsonObject node = doc.as<JsonObject>();
  std::string segment;
  for (const char* c = path; *c != '\0'; c++) {
    if (*c == '/') {
      JsonObject child = node[segment];
      if (child.isNull()) child = node[segment].to<JsonObject>();
      node = child;
      segment.clear();
    } else {
      segment += *c;
    }
  }
  // Converting the member proxy directly would return an unbound variant
  // for a missing key, so the value could never be set
  return node[segment].to<JsonVariant>();
}

/**
 * Settings that were moved, configurations of older firmware still store
 * them at the old location
 */
struct MovedSetting {
  const char* old_path;
  const char* path;
  // Switches that became texts: the values of off and on, else nullptr
  const char* off = nullptr;
  const char* on = nullptr;
  // Texts that got a prefix, e.g. "ECDSA " for "P-256", else nullptr
  const char* prefix = nullptr;
};

// clang-format off
static constexpr MovedSetting MOVED_SETTINGS[] = {
  // The I2C bus is shared by the light sensor and the real time clock
  {"sensor/light/pins/sda", "bus/i2c/pins/sda"},
  {"sensor/light/pins/scl", "bus/i2c/pins/scl"},
  // The key algorithm of the certificate was a switch for P-384, then the
  // curve of the ECDSA key
  {"network/web/certificate/p384", "network/web/certificate/algorithm", "ECDSA P-256", "ECDSA P-384"},
  {"network/web/certificate/curve", "network/web/certificate/algorithm", nullptr, nullptr, "ECDSA "},
};
// clang-format on

/**
 * Former defaults of texts, replaced by the current ones when loading. The
 * configuration stores every value, also defaults that were never changed.
 */
struct ReplacedValue {
  const char* path;
  const char* old_value;
  const char* value;
};

// clang-format off
static constexpr ReplacedValue REPLACED_VALUES[] = {
  // The GitHub account of the project was renamed
  {"update/url", "https://github.com/niklasbhv/esPINDMD/releases/latest/download/manifest.json", update::ota::DEFAULT_MANIFEST_URL},
};
// clang-format on

/**
 * Function used to replace a former default of a text with the current one
 */
static bool replaceFormerDefault(const char* path, std::string& value) {
  for (const ReplacedValue& replaced : REPLACED_VALUES) {
    if (strcmp(replaced.path, path) == 0 && value == replaced.old_value) {
      Serial.printf("Configuration: Replacing the former default of %s\r\n",
                    path);
      value = replaced.value;
      return true;
    }
  }
  return false;
}

/**
 * Function used to look up the value of a setting, falling back to its old
 * location if it was moved
 *
 * @param converted Holds the converted value of a switch that became a text
 */
static JsonVariantConst findSetting(const JsonDocument& doc, const char* path,
                                    JsonDocument& converted) {
  JsonVariantConst value = find(doc, path);
  if (!value.isNull()) return value;
  for (const MovedSetting& moved : MOVED_SETTINGS) {
    if (strcmp(moved.path, path) != 0) continue;
    JsonVariantConst old_value = find(doc, moved.old_path);
    // Moved more than once, a configuration has only one of the old ones
    if (old_value.isNull()) continue;
    if (moved.on && old_value.is<bool>()) {
      converted.set(old_value.as<bool>() ? moved.on : moved.off);
      return converted.as<JsonVariantConst>();
    }
    if (moved.prefix && old_value.is<const char*>()) {
      converted.set(std::string(moved.prefix) + old_value.as<const char*>());
      return converted.as<JsonVariantConst>();
    }
    return old_value;
  }
  return value;
}

/**
 * Function used to apply the values of a JSON document to the settings.
 * Missing, null, invalid or out of range values keep their current value.
 * Assigned transient settings are consumed after all values were applied,
 * as they may depend on others, e.g. the Wi-Fi password on the SSID.
 *
 * @param ignored Collects the ignored values with the reason, if given
 * @return true if a transient setting was assigned or a former default
 *         replaced, the configuration has to be saved then so the value is
 *         not applied again
 */
static bool fromJson(const JsonDocument& doc,
                     std::vector<std::string>* ignored = nullptr) {
  bool transient_assigned = false;
  bool replaced = false;
  std::vector<bool> assigned(settings::count, false);
  for (size_t i = 0; i < settings::count; i++) {
    const settings::Setting& setting = settings::all[i];
    JsonDocument converted;
    JsonVariantConst value = findSetting(doc, setting.path, converted);
    // Transient values are written back as null after being consumed
    if (value.isNull()) continue;
    auto ignore = [&setting, ignored](const std::string& reason) {
      Serial.printf("Configuration: Ignoring %s, %s\r\n", setting.path,
                    reason.c_str());
      if (ignored)
        ignored->push_back(std::string(setting.path) + ": " + reason);
    };
    std::visit(
        [&value, &setting, &assigned, &ignore, &replaced, i](auto* target) {
          using T = std::remove_pointer_t<decltype(target)>;
          if (!value.is<T>()) {
            ignore("invalid type");
            return;
          }
          T result = value.as<T>();
          if constexpr (std::is_same_v<T, std::string>) {
            replaced |= replaceFormerDefault(setting.path, result);
          }
          int32_t checked = 0;
          if constexpr (std::is_same_v<T, std::string>) {
            checked = result.length();
          } else {
            checked = static_cast<int32_t>(result);
          }
          if (!setting.accepts(checked)) {
            ignore("allowed is " + setting.range());
            return;
          }
          // Conflicts between pins aren't checked, they depend on the order
          std::string pin_error;
          if (setting.isPin() && !settings::usablePin(checked, pin_error)) {
            ignore(pin_error);
            return;
          }
          if constexpr (std::is_same_v<T, std::string>) {
            std::string error;
            if (!setting.isOption(result)) {
              ignore("allowed is " + setting.range());
              return;
            }
            if (setting.validate && !result.empty() &&
                !setting.validate(result, error)) {
              ignore(error);
              return;
            }
          }
          *target = result;
          assigned[i] = setting.hasFlag(settings::TRANSIENT);
        },
        setting.value);
  }
  for (size_t i = 0; i < settings::count; i++) {
    if (!assigned[i]) continue;
    transient_assigned = true;
    if (settings::all[i].consume) settings::all[i].consume();
  }
  return transient_assigned || replaced;
}

/**
 * Function used to write all settings into a JSON document
 *
 * @param internal Include the settings only kept in the internal flash
 * @return false if a setting could not be written, e.g. out of memory
 */
static bool toJson(JsonDocument& doc, bool internal) {
  doc.to<JsonObject>();
  bool ok = true;
  for (size_t i = 0; i < settings::count; i++) {
    const settings::Setting& setting = settings::all[i];
    if (!internal && setting.hasFlag(settings::INTERNAL)) continue;
    JsonVariant target = create(doc, setting.path);
    // Never stored, null keeps the current value and shows where to set it
    // in the file. An empty value would be applied on the next import.
    if (setting.hasFlag(settings::TRANSIENT)) continue;
    std::visit([&target, &ok](auto* value) { ok = target.set(*value) && ok; },
               setting.value);
  }
  return ok && !doc.overflowed();
}

/**
 * Function used to serialize all settings into a compact JSON string
 *
 * @return an empty string if the settings could not be serialized
 */
static std::string serialize() {
  JsonDocument doc;
  if (!toJson(doc, true)) return std::string();
  std::string json;
  serializeJson(doc, json);
  return json;
}

static bool saveToNvs(const std::string& json) {
  Preferences preferences;
  storage::flash::Guard flash_guard;
  if (!preferences.begin(NVS_NAMESPACE, false)) {
    controller::problems::report(
        SAVE_PROBLEM,
        "Failed to open the internal flash, changes are lost on reboot");
    return false;
  }
  bool ok = preferences.putString(NVS_KEY, json.c_str()) == json.length();
  preferences.end();
  if (!ok) {
    controller::problems::report(
        SAVE_PROBLEM,
        "Failed to write the internal flash, changes are lost on reboot");
  }
  return ok;
}

static bool saveToSd(const JsonDocument& doc) {
  // Writing the file is a sequence of operations on the card
  storage::sd::Sd::Lock lock;
  FsFile config_file;
  if (!storage::sd::Sd::openFileForWrite(CONFIG_TMP_FILE_PATH, config_file)) {
    controller::problems::report(
        SAVE_PROBLEM, "Failed to write %s on the SD card", CONFIG_FILE_PATH);
    return false;
  }
  size_t written = serializeJsonPretty(doc, config_file);
  // Closing flushes the file, a failure means the data is not on the card
  if (!storage::sd::Sd::closeFile(config_file) || written == 0) {
    controller::problems::report(
        SAVE_PROBLEM, "Failed to write %s on the SD card", CONFIG_FILE_PATH);
    return false;
  }
  if (!storage::sd::Sd::replaceFile(CONFIG_TMP_FILE_PATH, CONFIG_FILE_PATH)) {
    controller::problems::report(
        SAVE_PROBLEM, "Failed to replace %s on the SD card", CONFIG_FILE_PATH);
    return false;
  }
  return true;
}

bool Configuration::load() {
  Serial.println("Configuration: Loading configuration...");
  Preferences preferences;
  // Opening read only fails if nothing was stored yet
  if (!preferences.begin(NVS_NAMESPACE, true)) {
    Serial.println("Configuration: Nothing stored yet, using defaults");
    return false;
  }
  String json =
      preferences.isKey(NVS_KEY) ? preferences.getString(NVS_KEY) : String();
  preferences.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, json);
  if (err) {
    Serial.printf("Configuration: Invalid stored configuration: %s\r\n",
                  err.c_str());
    return false;
  }
  // Transient values in the internal flash were stored by older firmware,
  // they are consumed and overwritten, as are former defaults
  if (fromJson(doc)) save();
  return true;
}

/**
 * Function used to show the values of the configuration file that were
 * ignored in the web interface, the first few with their reason
 */
static void reportIgnored(const std::vector<std::string>& ignored) {
  if (ignored.empty()) {
    controller::problems::clear(FILE_PROBLEM);
    return;
  }
  constexpr size_t SHOWN = 3;
  std::string message = "Ignored " + std::to_string(ignored.size()) +
                        " invalid value" + (ignored.size() > 1 ? "s" : "") +
                        " of " + CONFIG_FILE_PATH + ", kept the current ones: ";
  for (size_t i = 0; i < ignored.size() && i < SHOWN; i++) {
    if (i) message += "; ";
    message += ignored[i];
  }
  if (ignored.size() > SHOWN) {
    message +=
        "; " + std::to_string(ignored.size() - SHOWN) + " more in the log";
  }
  // Each one was logged already
  controller::problems::set(FILE_PROBLEM, message);
}

bool Configuration::importFromSd() {
  if (!storage::sd::Sd::available()) return false;
  storage::sd::Sd::Lock lock;

  // If saving was interrupted between removing the old and renaming the
  // new file, only the temporary file is left
  if (!storage::sd::Sd::exists(CONFIG_FILE_PATH) &&
      storage::sd::Sd::exists(CONFIG_TMP_FILE_PATH)) {
    Serial.println("Configuration: Restoring interrupted save");
    storage::sd::Sd::replaceFile(CONFIG_TMP_FILE_PATH, CONFIG_FILE_PATH);
  }
  FsFile config_file;
  if (!storage::sd::Sd::openFile(CONFIG_FILE_PATH, config_file)) {
    Serial.println("Configuration: No configuration file on the SD card");
    return false;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, config_file);
  storage::sd::Sd::closeFile(config_file);
  if (err) {
    controller::problems::report(
        FILE_PROBLEM,
        "%s is invalid (%s) and was not imported, fix it on the card",
        CONFIG_FILE_PATH, err.c_str());
    return false;
  }

  std::string before = serialize();
  std::vector<std::string> ignored;
  // Consumed before writing anything, so a password set in the file is
  // replaced by its hash in the internal flash and in the file. The file is
  // rewritten even if nothing changed, so the value isn't applied again.
  // Former defaults in the file are replaced in it the same way.
  bool rewrite = fromJson(doc, &ignored);
  reportIgnored(ignored);
  if (rewrite) {
    Serial.println("Configuration: Imported the configuration file");
    save();
    return true;
  }
  std::string after = serialize();
  // Only write the internal flash if something changed
  if (!after.empty() && before != after) {
    Serial.println("Configuration: Imported the configuration file");
    saveToNvs(after);
  }
  return true;
}

bool Configuration::save() {
  Serial.println("Configuration: Saving configuration...");
  std::string json = serialize();
  // An incomplete document would replace the stored values with defaults
  if (json.empty()) {
    controller::problems::report(
        SAVE_PROBLEM, "Failed to save, the configuration is too large");
    return false;
  }
  bool ok = saveToNvs(json);
  // The configuration file is kept in sync, as it is imported on boot
  if (storage::sd::Sd::available()) {
    JsonDocument doc;
    if (toJson(doc, false)) {
      ok = saveToSd(doc) && ok;
    } else {
      controller::problems::report(
          SAVE_PROBLEM, "Failed to write %s, the configuration is too large",
          CONFIG_FILE_PATH);
      ok = false;
    }
  }
  if (ok) {
    Serial.println("Configuration: Saved configuration!");
    controller::problems::clear(SAVE_PROBLEM);
  }
  return ok;
}

}  // namespace storage::configuration
