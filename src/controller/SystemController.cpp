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

#include "SystemController.hpp"

#include <algorithm>

#include "controller/MemoryTrace.hpp"
#include "controller/Problems.hpp"
#include "update/Version.hpp"

static void startI2c(bool light, bool climate);
static void stopUnusedI2c(const sensor::light::LightSensor* light,
                          const rtc::Rtc* rtc,
                          const sensor::climate::Shtc3* climate);

/**
 * Function used to initialize the SystemController
 */
void SystemController::begin() {
  // The configuration is loaded from the internal flash first, as it
  // contains the pins of the SD card and the matrix. The values before
  // are the defaults, e.g. for a factory reset.
  storage::settings::captureDefaults();
  storage::configuration::Configuration::load();
  // After waking up early from a deep sleep, the device sleeps again before
  // anything is shown on the matrix. It needs the time of the RTC, as the
  // timer of the deep sleep is not accurate.
  controller::deep_sleep::DeepSleep::resumeIfEarly([](time_t& now) {
    startI2c(false, false);
    std::unique_ptr<rtc::Rtc> rtc = rtc::find();
    bool ok = rtc && rtc->read(now);
    stopUnusedI2c(nullptr, nullptr, nullptr);
    return ok;
  });
  // The matrix is on after powering on or any other boot, also within the
  // time frame of the sleep schedule. The schedule takes over from the next
  // time frame on, so power cycling always brings the device back.
  _sleep.skipCurrentTimeFrame();

  controller::memory::trace("boot");
  Serial.println("SystemController: Initializing the hardware components...");
  // A config.json on the SD card overrides the stored configuration
  _sd = std::make_unique<storage::sd::Sd>();
  if (_sd->begin()) {
    createSdStructure();
    storage::configuration::Configuration::importFromSd();
    // The own CA is used by the update check and MQTT
    network::trust::TrustStore::begin();
    // The imported file may contain the pins that just failed, store the
    // working ones instead so the configuration fixes itself
    if (_sd->restoreWorkingPins()) {
      storage::configuration::Configuration::save();
    }
  }
  delay(2000);
  // The fonts and formats of the clock, from the final configuration
  display::fonts::select();
  application::clock::time_format::select();
  // setup the matrix configuration
  controller::memory::trace("SD card and configuration");
  display::matrix::Matrix::begin();
  controller::memory::trace("matrix");
  display::matrix::Matrix::printLogo();
  setupI2c();
  // Index the GIFs if they changed, showing the number of indexed GIFs on
  // the matrix
  if (_sd->available()) {
    display::matrix::Matrix::printLines({"Checking GIFs"});
    _sd->indexGifs([](uint32_t count) {
      if (count % INDEX_PROGRESS_STEP != 0) return;
      display::matrix::Matrix::printLines({"Indexing GIFs", String(count)});
    });
    display::matrix::Matrix::printLines(
        {"Indexed GIFs", String(_sd->gifCount())});
    delay(NOTICE_MS);
    display::matrix::Matrix::printLogo();
  }
  // setup the Wi-Fi configuration, the setup portal runs in the background
  network::wifi::PortalCallbacks callbacks;
  // Show how to reach the setup portal while it is open
  callbacks.on_open = [this]() { showPortalScreen(); };
  callbacks.on_close = [](bool connected) {
    // Keep the credentials entered in the portal
    if (connected) storage::configuration::Configuration::save();
    display::matrix::Matrix::clearScreen();
  };
  _wifi = std::make_unique<network::wifi::Wifi>(std::move(callbacks));
  // The NTP server offered by DHCP is taken from the lease
  application::clock::Clock::acceptDhcpServers();
  _wifi->begin();
  controller::memory::trace("Wi-Fi");
  Serial.println("SystemController: Initialized the hardware components!");
  Serial.println("SystemController: Initializing the software components...");
  // setup the clock, restores the time from the RTC if available
  _clock = std::make_unique<application::clock::Clock>();
  _clock->begin(_rtc.get());
  _ota.begin();
  // setup MQTT if enabled
  if (network::mqtt::enable) setupMqtt();
  controller::memory::trace("clock, updates and MQTT");
  // setup the web interface, it starts once the network is ready
  setupWeb();
  controller::memory::trace("web interface setup");
  // setup the gif library
  _gif.begin(LITTLE_ENDIAN_PIXELS);
  // setup the configuration menu
  setupCli();
  Serial.println("SystemController: Initialized the software components!");
  delay(2000);

  // The setup screen of the Wi-Fi portal takes precedence
  if (!_sd->available() && !_wifi->portalActive()) {
    display::matrix::Matrix::printLines({"No SD card", "Clock only"});
    delay(NOTICE_MS);
  }
}

/**
 * Function used to create the directories the device uses on the SD card,
 * so the places for the GIFs and the certificates are easy to find
 */
void SystemController::createSdStructure() {
  storage::sd::Sd::createDirectory(storage::sd::GIF_ROOT_PATH);
  if (storage::sd::Sd::createDirectory(network::trust::CERTIFICATE_DIRECTORY)) {
    storage::sd::Sd::writeFileIfMissing(
        network::trust::README_PATH,
        "Certificates of the device, in PEM format.\r\n"
        "\r\n"
        "ca.crt  Optional. Own CA, e.g. of a self-hosted update server or\r\n"
        "        MQTT broker. It is trusted in addition to the public CAs\r\n"
        "        built into the firmware, by the update check and by MQTT.\r\n"
        "mqtt/   Certificates only used by MQTT, see mqtt/README.txt.\r\n"
        "web/    Optional certificate of the web interface, see\r\n"
        "        web/README.txt.\r\n"
        "\r\n"
        "The certificates can also be imported on the Certificates page of\r\n"
        "the web interface, which writes them here.\r\n"
        "The files are read on boot, reboot after changing them.\r\n");
  }
  if (storage::sd::Sd::createDirectory(network::mqtt::CERTIFICATE_DIRECTORY)) {
    storage::sd::Sd::writeFileIfMissing(
        network::mqtt::CERTIFICATE_README_PATH,
        "Certificates for MQTT over TLS (network/mqtt/tls), all in PEM "
        "format.\r\n"
        "\r\n"
        "ca.crt      Optional. CA that issued the certificate of the\r\n"
        "            broker, only this CA is trusted for MQTT then. Without\r\n"
        "            it, the public CAs built into the firmware and\r\n"
        "            ../ca.crt are used.\r\n"
        "client.crt  Optional, together with client.key. Certificate the\r\n"
        "            device authenticates itself with at the broker.\r\n"
        "client.key  Unencrypted private key of client.crt. It is encrypted\r\n"
        "            on boot with a key only this device has, saved as\r\n"
        "            client.key.enc and the unencrypted file is deleted.\r\n"
        "            Keep a copy elsewhere, e.g. for other devices.\r\n"
        "\r\n"
        "The files are read on boot, reboot after changing them.\r\n");
  }
  if (storage::sd::Sd::createDirectory(
          network::certificate::IMPORTED_FILES.directory)) {
    storage::sd::Sd::writeFileIfMissing(
        "/certs/web/README.txt",
        "Certificate of the web interface replacing the self-signed one,\r\n"
        "e.g. issued by an own CA the browsers trust. Both in PEM format.\r\n"
        "\r\n"
        "server.crt  The certificate, optionally followed by the\r\n"
        "            intermediate certificates of its chain.\r\n"
        "server.key  Unencrypted private key of server.crt. It is encrypted\r\n"
        "            on boot with a key only this device has, saved as\r\n"
        "            server.key.enc and the unencrypted file is deleted.\r\n"
        "\r\n"
        "If they can't be used, the self-signed certificate is used.\r\n"
        "The files are read on boot, reboot after changing them.\r\n");
  }
}

/**
 * Function used to check that the pins of the external I2C bus don't
 * collide with the matrix or the SD card, as starting the bus on them would
 * break these
 */
static bool externalI2cPinsFree() {
  namespace matrix = display::matrix;
  namespace sd = storage::sd;
  namespace i2c = bus::i2c;
  const int16_t used[] = {matrix::pins_r1, matrix::pins_g1,  matrix::pins_b1,
                          matrix::pins_r2, matrix::pins_g2,  matrix::pins_b2,
                          matrix::pins_a,  matrix::pins_b,   matrix::pins_c,
                          matrix::pins_d,  matrix::pins_e,   matrix::pins_lat,
                          matrix::pins_oe, matrix::pins_clk, sd::pins_miso,
                          sd::pins_mosi,   sd::pins_clk,     sd::pins_cs};
  for (int16_t pin : used) {
    if (pin >= 0 && (pin == i2c::pins_sda || pin == i2c::pins_scl)) {
      controller::problems::report(
          i2c::PROBLEM,
          "GPIO %d is also used by the matrix or the SD card, so the light "
          "sensor and an external real time clock are not used. Change "
          "bus/i2c/pins or run the action pins/reset",
          pin);
      return false;
    }
  }
  return true;
}

/**
 * Function used to start the I2C buses: the external one of the STEMMA QT /
 * Qwiic port if its pins are free, and the onboard one of the board for its
 * real time clock and its temperature and humidity sensor
 *
 * @param light Whether the light sensor is going to be searched for
 * @param climate Whether the onboard SHTC3 is going to be searched for
 */
static void startI2c(bool light, bool climate) {
  namespace i2c = bus::i2c;
  if ((light || rtc::enable) && externalI2cPinsFree()) {
    i2c::external().begin(i2c::pins_sda, i2c::pins_scl);
  }
  if ((rtc::enable || climate) && i2c::internal()) {
    i2c::internal()->begin(i2c::INTERNAL_SDA, i2c::INTERNAL_SCL);
  }
}

/**
 * Function used to release the pins of the buses without a device found
 */
static void stopUnusedI2c(const sensor::light::LightSensor* light,
                          const rtc::Rtc* rtc,
                          const sensor::climate::Shtc3* climate) {
  namespace i2c = bus::i2c;
  if (!light && !(rtc && &rtc->bus() == &i2c::external())) {
    i2c::external().end();
  }
  if (i2c::internal() && !climate && !(rtc && &rtc->bus() == i2c::internal())) {
    i2c::internal()->end();
  }
}

/**
 * Function used to look for the optional light sensor on the external I2C
 * bus, for a real time clock on both buses and for the temperature and
 * humidity sensor on the onboard bus. Without any device found on a bus,
 * its pins are released again.
 */
void SystemController::setupI2c() {
  namespace climate = sensor::climate;
  if (!sensor::light::enable && !rtc::enable && !climate::enable) return;
  startI2c(sensor::light::enable, climate::enable);
  if (sensor::light::enable && bus::i2c::external().started()) {
    _light = sensor::light::find(bus::i2c::external());
  }
  if (rtc::enable) _rtc = rtc::find();
  // Only searched on the onboard bus, its address is also used by I2C
  // multiplexers, which would take the commands as a channel selection
  bus::i2c::I2c* internal = bus::i2c::internal();
  if (climate::enable && internal && internal->started()) {
    _climate = std::make_unique<climate::Shtc3>(*internal);
    if (_climate->probe()) {
      Serial.printf("Climate: Found a %s at 0x%02X on the %s bus\r\n",
                    _climate->name(), _climate->address(), internal->name());
    } else {
      _climate.reset();
    }
  }
  stopUnusedI2c(_light.get(), _rtc.get(), _climate.get());
}

/**
 * Function used to set up MQTT and connect it to the matrix and the updater
 */
void SystemController::setupMqtt() {
  network::mqtt::Handlers handlers;
  handlers.on_light_command =
      [this](const network::mqtt::LightCommand& command) {
        if (command.brightness &&
            *command.brightness != display::matrix::brightness) {
          display::matrix::Matrix::setBrightness(*command.brightness);
          // Saving is deferred to bundle changes, e.g. from a slider
          _config_changed_at = millis();
          _config_dirty = true;
        }
        if (command.colour) {
          // Used for all text, shown from the next redraw on
          application::clock::colour_r = command.colour->r;
          application::clock::colour_g = command.colour->g;
          application::clock::colour_b = command.colour->b;
          _config_changed_at = millis();
          _config_dirty = true;
        }
        if (command.on) setPowerManually(*command.on);
      };
  handlers.get_light_state = []() {
    return network::mqtt::LightState{
        display::matrix::Matrix::isOn(), display::matrix::brightness,
        network::mqtt::Colour{application::clock::colour_r,
                              application::clock::colour_g,
                              application::clock::colour_b}};
  };
  handlers.on_install = [this]() { _ota.requestInstall(); };
  handlers.on_gif_order = [this](bool random) {
    if (random == storage::sd::play_random) return;
    storage::sd::play_random = random;
    _config_changed_at = millis();
    _config_dirty = true;
  };
  handlers.get_gif_random = []() { return storage::sd::play_random; };
  // The light sensor entities are only exposed if a sensor is connected
  if (_light) {
    handlers.get_illuminance = [this]() {
      return _light->responding() ? _light->lux() : -1.0f;
    };
    handlers.on_auto_brightness = [this](bool enable) {
      if (enable == display::matrix::dimming_enable) return;
      display::matrix::dimming_enable = enable;
      // Applies the brightness with or without dimming
      display::matrix::Matrix::setBrightness(display::matrix::brightness);
      _config_changed_at = millis();
      _config_dirty = true;
    };
    handlers.get_auto_brightness = []() {
      return display::matrix::dimming_enable;
    };
  }
  handlers.get_time_source = [this]() {
    return application::clock::Clock::sourceName(_clock->source());
  };
  // The temperature of the RTC is only exposed if a RTC is connected
  if (_rtc && _rtc->hasTemperature()) {
    handlers.get_rtc_temperature = [this]() { return _rtc->temperature(); };
  }
  if (_rtc) {
    handlers.get_rtc_battery_low = [this]() { return _rtc->lostAtPowerOn(); };
  }
  // The temperature and humidity are only exposed if a SHTC3 was found
  if (_climate) {
    handlers.get_climate = [this]() {
      return network::mqtt::Climate{_climate->temperature(),
                                    _climate->humidity()};
    };
  }
  handlers.get_sleep = []() {
    return network::mqtt::SleepState{application::sleep::enable,
                                     application::sleep::start,
                                     application::sleep::end};
  };
  handlers.on_sleep_enable = [this](bool enable) {
    if (enable == application::sleep::enable) return;
    application::sleep::enable = enable;
    _config_changed_at = millis();
    _config_dirty = true;
  };
  handlers.on_sleep_time = [this](bool start, const std::string& time) {
    std::string error;
    if (!application::sleep::validTime(time, error)) return false;
    std::string& target =
        start ? application::sleep::start : application::sleep::end;
    if (target != time) {
      target = time;
      _config_changed_at = millis();
      _config_dirty = true;
    }
    return true;
  };
  handlers.get_show_times = []() {
    return network::mqtt::ShowTimes{application::clock::show_time_s,
                                    application::clock::show_date_s};
  };
  handlers.on_show_time = [this](bool date, int32_t seconds) {
    if (seconds < application::clock::SHOW_MIN_S ||
        seconds > application::clock::SHOW_MAX_S) {
      return false;
    }
    uint16_t& target = date ? application::clock::show_date_s
                            : application::clock::show_time_s;
    if (target != seconds) {
      target = static_cast<uint16_t>(seconds);
      _config_changed_at = millis();
      _config_dirty = true;
    }
    return true;
  };
  handlers.get_update_state = [this]() {
    const update::ota::Release& latest = _ota.latest();
    network::mqtt::UpdateState state;
    state.installed_version = update::ota::Ota::installedVersion();
    // Until a release is known the installed version is the latest one
    state.latest_version =
        _ota.checked() ? latest.version : state.installed_version;
    state.release_url = latest.release_url;
    state.release_summary = latest.release_summary;
    state.in_progress = _ota.installing();
    state.percentage = _ota.progress();
    return state;
  };
  _mqtt = std::make_unique<network::mqtt::Mqtt>(std::move(handlers));
  _mqtt->begin(_wifi->hostname());
}

/**
 * Function used to create the actions shared by the serial menu and the
 * web interface
 */
std::vector<controller::Action> SystemController::createActions() {
  using controller::ActionResult;
  std::vector<controller::Action> actions;
  actions.push_back(
      {"network/wifi/reset",
       "Forget the Wi-Fi credentials and reboot into the setup portal", true,
       nullptr, [this](const std::string&) {
         _wifi->reset();
         storage::configuration::Configuration::save();
         requestRestart();
         return ActionResult{true, "Forgot the Wi-Fi credentials, rebooting"};
       }});
  actions.push_back(
      {"update/check", "Check for a new firmware", false, nullptr,
       [this](const std::string&) {
         bool ok = _ota.check();
         if (_mqtt) _mqtt->publishUpdateState();
         if (!ok)
           return ActionResult{false, "Checking for a new firmware failed"};
         if (_ota.updateAvailable()) {
           return ActionResult{
               true, "Firmware " + _ota.latest().version + " is available"};
         }
         return ActionResult{true, "The firmware is up to date"};
       }});
  actions.push_back({"update/install", "Install the latest firmware", true,
                     nullptr, [this](const std::string&) {
                       if (!_ota.updateAvailable()) {
                         return ActionResult{
                             false, "No update available, run check first"};
                       }
                       _ota.requestInstall();
                       return ActionResult{true, "Installing firmware " +
                                                     _ota.latest().version};
                     }});
  actions.push_back(
      {"network/web/login/reset",
       "Reset the login of the web interface to the default user and "
       "password, e.g. after forgetting the password. It has to be changed "
       "on the next login.",
       true, nullptr, [](const std::string&) {
         network::auth::Auth::resetLogin();
         storage::configuration::Configuration::save();
         return ActionResult{true, std::string("Reset the login to ") +
                                       network::auth::DEFAULT_USERNAME + " / " +
                                       network::auth::DEFAULT_PASSWORD};
       }});
  actions.push_back(
      {"network/web/certificate/renew",
       "Generate a new self-signed certificate for the web interface and "
       "reboot, an imported certificate is removed. The browser asks to "
       "trust the new one",
       true, nullptr, [this](const std::string&) {
         namespace certificate = network::certificate;
         if (!certificate::Certificate::remove() ||
             (storage::sd::Sd::available() &&
              !network::certificate_files::remove(
                  certificate::IMPORTED_FILES))) {
           return ActionResult{false, "Failed to remove the certificate"};
         }
         requestRestart();
         return ActionResult{
             true, "Removed the certificate, rebooting to generate a new one"};
       }});
  actions.push_back(
      {"display/matrix/test",
       "Turn the test pattern on or off: each 64 pixel wide block in its "
       "own colour (red, green, blue, white) with its number, black lines "
       "every 16 columns and every 16 rows. It stays until it is turned off.",
       false, nullptr, [this](const std::string&) {
         bool on = !display::matrix::Matrix::testPattern();
         display::matrix::Matrix::setTestPattern(on);
         if (!on) return ActionResult{true, "Test pattern off"};
         return ActionResult{true, "Test pattern on, run again to turn it off"};
       }});
  actions.push_back(
      {"pins/reset",
       "Set the pins of the matrix, the SD card and the I2C bus back to the "
       "defaults of this board and reboot, e.g. after a configuration of "
       "another board was imported",
       true, nullptr, [this](const std::string&) {
         if (!storage::settings::resetPinsToDefaults()) {
           return ActionResult{true, "The pins already are the defaults"};
         }
         if (!storage::configuration::Configuration::save()) {
           return ActionResult{
               false,
               "Reset the pins, but saving failed, they are lost on "
               "the next reboot"};
         }
         requestRestart();
         return ActionResult{true, "Reset the pins to the defaults, rebooting"};
       }});
  actions.push_back({"system/reboot", "Reboot the device", true, nullptr,
                     [this](const std::string&) {
                       requestRestart();
                       return ActionResult{true, "Rebooting"};
                     }});
  actions.push_back(
      {"system/factory_reset",
       "Set all settings back to their defaults, including the Wi-Fi "
       "credentials and the login and certificate of the web interface, "
       "keep the files on the SD card (GIFs, certificates, config.json "
       "rewritten with the defaults) and reboot",
       true, nullptr, [this](const std::string&) {
         // Wipes the Wi-Fi password and the credentials of the Wi-Fi stack
         _wifi->reset();
         if (!storage::settings::resetToDefaults()) {
           return ActionResult{false, "The defaults are not known"};
         }
         // Written to the internal flash and the config.json on the SD
         // card, so the old values are not imported again on boot
         bool saved = storage::configuration::Configuration::save();
         bool certificate_removed = network::certificate::Certificate::remove();
         requestRestart();
         if (!saved) {
           return ActionResult{
               false,
               "Reset the settings, but saving failed, the stored ones "
               "are loaded again on the next boot. Rebooting"};
         }
         std::string message = "Reset all settings to the defaults";
         if (!storage::sd::Sd::available()) {
           message += "\nThe SD card is not available, a ";
           message += storage::configuration::CONFIG_FILE_PATH;
           message += " on it is imported again once it is";
         }
         if (!certificate_removed) {
           message += "\nFailed to remove the certificate of the web interface";
         }
         message += std::string("\nThe login is ") +
                    network::auth::DEFAULT_USERNAME + " / " +
                    network::auth::DEFAULT_PASSWORD + ", rebooting";
         return ActionResult{true, message};
       }});
  addClockActions(actions);
  return actions;
}

/**
 * Function used to apply settings that take effect immediately, invoked
 * after a setting was changed using the serial menu or the web interface
 */
void SystemController::onSettingChanged(
    const storage::settings::Setting& setting) {
  if (setting.hasFlag(storage::settings::MATRIX)) {
    _matrix_restart_requested = true;
    _matrix_changed_at = millis();
  }
  auto* value = std::get_if<uint8_t*>(&setting.value);
  if (value && *value == &display::matrix::brightness) {
    display::matrix::Matrix::setBrightness(display::matrix::brightness);
    if (_mqtt) _mqtt->publishLightState();
  }
  if (value && *value == &display::matrix::dimming_min) {
    display::matrix::Matrix::setBrightness(display::matrix::brightness);
  }
  // Keep Home Assistant in sync with the text colour
  if (value && (*value == &application::clock::colour_r ||
                *value == &application::clock::colour_g ||
                *value == &application::clock::colour_b)) {
    if (_mqtt) _mqtt->publishLightState();
  }
  auto* flag = std::get_if<bool*>(&setting.value);
  if (flag && *flag == &storage::sd::play_random) {
    if (_mqtt) _mqtt->publishGifOrderState();
  }
  if (flag && *flag == &display::matrix::dimming_enable) {
    display::matrix::Matrix::setBrightness(display::matrix::brightness);
    if (_mqtt) _mqtt->publishAutoBrightnessState();
  }
  // Keep Home Assistant in sync with the show times
  auto* seconds = std::get_if<uint16_t*>(&setting.value);
  if (seconds && (*seconds == &application::clock::show_time_s ||
                  *seconds == &application::clock::show_date_s)) {
    if (_mqtt) _mqtt->publishShowTimeState();
  }
  auto* text = std::get_if<std::string*>(&setting.value);
  if ((flag && *flag == &application::sleep::enable) ||
      (text && (*text == &application::sleep::start ||
                *text == &application::sleep::end))) {
    if (_mqtt) _mqtt->publishSleepState();
  }
  if (text && *text == &application::clock::ntp_timezone) {
    application::clock::Clock::applyTimezone();
  }
  if (text && (*text == &application::clock::format_time ||
               *text == &application::clock::format_date)) {
    application::clock::time_format::select();
  }
  if ((text && (*text == &application::clock::font_time ||
                *text == &application::clock::font_date)) ||
      (value && (*value == &application::clock::font_size_time ||
                 *value == &application::clock::font_size_date))) {
    display::fonts::select();
  }
  // Passwords are replaced by their stored form right away
  if (setting.hasFlag(storage::settings::TRANSIENT) && setting.consume) {
    setting.consume();
  }
  // Changed credentials end all sessions of the web interface
  if (text && *text == &network::auth::password) {
    network::auth::Auth::sync();
  }
  if (text && *text == &network::auth::username) {
    network::auth::Auth::sync();
  }
}

/**
 * Function used to set up the configuration menu
 */
void SystemController::setupCli() {
  _cli = std::make_unique<cli::Cli>(
      [this](const storage::settings::Setting& setting) {
        onSettingChanged(setting);
      },
      createActions(), [this]() { printDeviceInfo(); },
      [this](const storage::settings::Setting& setting) {
        return unavailable(setting);
      });
  _cli->begin();
}

/**
 * Function used to check if a setting can be changed with the connected
 * hardware and the current settings, shared by the serial menu and the
 * web interface. The values of unavailable settings are kept, e.g. for
 * when the hardware is back.
 */
storage::settings::Unavailable SystemController::unavailable(
    const storage::settings::Setting& setting) {
  const void* value =
      std::visit([](auto* target) { return static_cast<const void*>(target); },
                 setting.value);
  // Features missing their hardware can still be turned off
  if (value == &application::sleep::deep && !_rtc) {
    return {"Needs a connected real time clock", true};
  }
  // The light sensor is only searched for on boot
  if ((value == &display::matrix::dimming_enable ||
       value == &display::matrix::dimming_min ||
       value == &sensor::light::full_lux) &&
      !_light) {
    return {sensor::light::enable
                ? "Needs a connected light sensor, found on boot"
                : "Needs the light sensor, turn on sensor/light/enable and "
                  "reboot",
            true};
  }
  // The SHTC3 is only searched for on boot
  if (value == &sensor::climate::offset && !_climate) {
    return {sensor::climate::enable
                ? "Needs the onboard SHTC3 of the board, found on boot"
                : "Needs the SHTC3, turn on sensor/climate/enable and reboot",
            true};
  }
  // Settings of another setting, nothing to turn off
  storage::settings::Dependency needs = dependency(setting);
  if (!needs.met()) return {needs.reason};
  return {};
}

/**
 * Function used to get the setting a setting only takes effect with, also
 * sent to the web interface so it can follow changes not saved yet
 */
storage::settings::Dependency SystemController::dependency(
    const storage::settings::Setting& setting) {
  static constexpr const char SM16380_PREFIX[] = "display/matrix/sm16380/";
  if (strncmp(setting.path, SM16380_PREFIX, sizeof(SM16380_PREFIX) - 1) == 0) {
    return {"display/matrix/driver", display::matrix::DRIVER_SM16380,
            "Only used by the sm16380 driver, see display/matrix/driver"};
  }
  return {};
}

/**
 * Function used to set up the web interface
 */
void SystemController::setupWeb() {
  network::web::Handlers handlers;
  handlers.get_state = [this](JsonObject state) { fillState(state); };
  handlers.on_change = [this](const storage::settings::Setting& setting) {
    onSettingChanged(setting);
  };
  handlers.on_power = [this](bool on) {
    setPowerManually(on);
    if (_mqtt) _mqtt->publishLightState();
  };
  handlers.on_reboot = [this]() { requestRestart(); };
  handlers.unavailable = [this](const storage::settings::Setting& setting) {
    return unavailable(setting);
  };
  handlers.dependency = dependency;
  // The values used while these settings are empty
  handlers.placeholder = [](const storage::settings::Setting& setting) {
    auto* text = std::get_if<std::string*>(&setting.value);
    if (text && *text == &network::mqtt::client_id) {
      return network::mqtt::nodeId();
    }
    return std::string();
  };
  _web = std::make_unique<network::web::Web>(
      std::move(handlers), createActions(), _wifi->hostname());
  // Generating the certificate on the first boot blocks for a moment, the
  // notice keeps the device from being mistaken for being stuck
  bool notice_shown = false;
  _web->begin([&notice_shown]() {
    notice_shown = true;
    display::matrix::Matrix::printLines(
        {"Generating HTTPS", "certificate", "Please wait..."});
  });
  if (notice_shown) {
    if (_wifi->portalActive()) {
      showPortalScreen();
    } else {
      display::matrix::Matrix::printLogo();
    }
  }
}

/**
 * Function used to show how to reach the Wi-Fi setup portal
 */
void SystemController::showPortalScreen() {
  display::matrix::Matrix::printLines(
      {"Wi-Fi Setup", String("SSID: ") + _wifi->apSsid().c_str(),
       String("Pass: ") + _wifi->apPassword().c_str(),
       WiFi.softAPIP().toString()});
}

/**
 * Function used to add the actions for setting and syncing the time
 */
void SystemController::addClockActions(
    std::vector<controller::Action>& actions) {
  using controller::ActionResult;
  actions.push_back(
      {"application/clock/set", "Set the local date and time", false,
       "2026-11-20 14:30, 14:30 or @1795000000 (UTC)",
       [this](const std::string& input) {
         time_t utc;
         std::string error;
         if (!application::clock::Clock::parse(input, utc, error)) {
           return ActionResult{false, "Invalid time: " + error};
         }
         bool stored = _clock->set(utc);
         std::string message = std::string("Time set to ") +
                               _clock->format("%Y-%m-%d %H:%M:%S %Z").c_str() +
                               "\n";
         if (stored) {
           message += "Stored in the RTC, kept across reboots";
         } else if (_rtc) {
           message += "Failed to store the time in the RTC";
         } else {
           message += "No RTC connected, the time is lost on power loss";
         }
         if (application::clock::ntp_enable) {
           message +=
               "\nNote: NTP is enabled and overrides it on the next sync";
         }
         return ActionResult{true, message};
       }});
  actions.push_back(
      {"application/clock/sync", "Sync the time with the NTP server now", false,
       nullptr, [this](const std::string&) {
         if (!_clock->syncNow()) {
           return ActionResult{false,
                               "NTP is disabled, enable "
                               "application/clock/ntp/enable first"};
         }
         if (WiFi.status() != WL_CONNECTED) {
           return ActionResult{true,
                               "Not connected to Wi-Fi, syncing as soon as "
                               "it is connected"};
         }
         return ActionResult{true, "Requested a sync"};
       }});
}

/**
 * Function used to add the state of the clock, the I2C devices and the web
 * interface to the info screen of the menu
 */
void SystemController::printDeviceInfo() {
  namespace clock = application::clock;
  if (_wifi && WiFi.status() == WL_CONNECTED) {
    std::string servers;
    for (size_t i = 0; i < network::wifi::DNS_SERVERS; i++) {
      network::wifi::DnsServer server = _wifi->dnsServer(i);
      if (server.address == IPAddress(0, 0, 0, 0)) continue;
      if (!servers.empty()) servers += ", ";
      servers += server.address.toString().c_str();
      servers += server.configured ? " (configured)" : " (DHCP)";
    }
    Serial.printf("DNS:       %s\r\n", servers.empty() ? "-" : servers.c_str());
  }
  if (_clock && _clock->synced()) {
    Serial.printf("Time:      %s (%s)\r\n",
                  _clock->format("%Y-%m-%d %H:%M:%S %Z").c_str(),
                  clock::Clock::sourceName(_clock->source()));
  } else {
    Serial.println("Time:      Unknown");
  }
  if (_clock && clock::ntp_enable) {
    // In the order they are tried
    std::string servers;
    for (const auto& server : clock::Clock::servers()) {
      if (!servers.empty()) servers += ", ";
      servers += server.address + (server.dhcp ? " (DHCP)" : "");
    }
    Serial.printf("NTP:       %s\r\n", servers.empty() ? "-" : servers.c_str());
    if (!_clock->syncServer().empty()) {
      Serial.printf("           last synced with %s\r\n",
                    _clock->syncServer().c_str());
    }
  }
  if (!_rtc) {
    Serial.println("RTC:       Not connected");
  } else if (!_rtc->responding()) {
    Serial.println("RTC:       Not responding");
  } else {
    Serial.printf("RTC:       %s on the %s bus, %s", _rtc->name(),
                  _rtc->bus().name(),
                  _rtc->valid() ? "time valid" : "time lost");
    if (_rtc->lostAtPowerOn()) Serial.print(", battery low");
    if (_rtc->hasTemperature()) {
      Serial.printf(", %.2f C", _rtc->temperature());
    }
    Serial.print("\r\n");
  }
  if (!_climate) {
    Serial.println("Climate:   Not connected");
  } else if (!_climate->responding()) {
    Serial.printf("Climate:   %s not responding\r\n", _climate->name());
  } else {
    Serial.printf("Climate:   %s, %.1f C, %.1f %%\r\n", _climate->name(),
                  _climate->temperature(), _climate->humidity());
  }
  if (!_light) {
    Serial.println("Light:     Not connected");
  } else if (!_light->responding()) {
    Serial.printf("Light:     %s not responding\r\n", _light->name());
  } else {
    Serial.printf("Light:     %s, %.1f lx\r\n", _light->name(), _light->lux());
  }
  if (_web && _web->started()) {
    Serial.printf("Web:       https://%s.local\r\n", _wifi->hostname().c_str());
    Serial.printf(
        "Cert:      %s, %s\r\n",
        _web->certificateImported() ? "Imported" : "Self-signed, generated",
        _web->certificateAlgorithm());
    Serial.printf("           %s\r\n", _web->fingerprint().c_str());
  } else {
    Serial.println("Web:       Waiting for the network");
  }
  if (network::auth::Auth::defaultPassword()) {
    Serial.printf("Login:     %s / %s (default, change on first login)\r\n",
                  network::auth::username.c_str(),
                  network::auth::DEFAULT_PASSWORD);
  } else {
    Serial.printf("Login:     %s\r\n", network::auth::username.c_str());
  }
  Serial.printf("GIFs:      %lu frames, %lu late (max %lu ms late)\r\n",
                static_cast<unsigned long>(_rendered_frames.load()),
                static_cast<unsigned long>(_late_frames.load()),
                static_cast<unsigned long>(_max_late_ms.load()));
}

/**
 * Function used to fill the state of the device shown by the web interface
 */
void SystemController::fillState(JsonObject state) {
  JsonObject device = state["device"].to<JsonObject>();
  device["version"] = ESPINDMD_VERSION;
  device["environment"] = ESPINDMD_ENV;
  device["hostname"] = _wifi->hostname();
  device["mac"] = WiFi.macAddress();
  device["uptime"] = millis() / 1000;
  device["free_heap"] = ESP.getFreeHeap();
  JsonObject render = device["render"].to<JsonObject>();
  render["frames"] = _rendered_frames.load();
  render["late"] = _late_frames.load();
  render["max_late_ms"] = _max_late_ms.load();

  // Shown in the web interface until they are resolved
  JsonArray problems = state["problems"].to<JsonArray>();
  uint32_t now = millis();
  for (const controller::problems::Problem& problem :
       controller::problems::list()) {
    JsonObject entry = problems.add<JsonObject>();
    entry["title"] = problem.title;
    entry["message"] = problem.message;
    entry["age"] = (now - problem.since_ms) / 1000;
  }

  JsonObject wifi = state["wifi"].to<JsonObject>();
  wifi["connected"] = WiFi.status() == WL_CONNECTED;
  wifi["ssid"] = WiFi.SSID();
  wifi["rssi"] = WiFi.RSSI();
  wifi["ip"] = WiFi.localIP().toString();
  // The primary and the secondary server
  JsonArray dns = wifi["dns"].to<JsonArray>();
  for (size_t i = 0; _wifi && i < network::wifi::DNS_SERVERS; i++) {
    network::wifi::DnsServer server = _wifi->dnsServer(i);
    JsonObject entry = dns.add<JsonObject>();
    if (server.address != IPAddress(0, 0, 0, 0)) {
      entry["address"] = server.address.toString();
    }
    entry["configured"] = server.configured;
    if (server.offered != IPAddress(0, 0, 0, 0)) {
      entry["offered"] = server.offered.toString();
    }
  }

  JsonObject time = state["time"].to<JsonObject>();
  time["synced"] = _clock->synced();
  if (_clock->synced()) time["local"] = _clock->format("%Y-%m-%d %H:%M:%S %Z");
  time["source"] = application::clock::Clock::sourceName(_clock->source());
  if (application::clock::ntp_enable) {
    JsonObject ntp = time["ntp"].to<JsonObject>();
    if (!_clock->dhcpServer().empty()) ntp["dhcp"] = _clock->dhcpServer();
    // In the order they are tried
    JsonArray servers = ntp["servers"].to<JsonArray>();
    for (const auto& server : application::clock::Clock::servers()) {
      JsonObject entry = servers.add<JsonObject>();
      entry["address"] = server.address;
      entry["dhcp"] = server.dhcp;
      entry["answering"] = server.answering;
      entry["silent"] = server.silent;
    }
    if (!_clock->syncServer().empty()) {
      ntp["synced_with"] = _clock->syncServer();
      ntp["synced_with_dhcp"] = _clock->syncServerFromDhcp();
    }
  }

  JsonObject display = state["display"].to<JsonObject>();
  display["on"] = display::matrix::Matrix::isOn();
  display["brightness"] = display::matrix::brightness;
  display["auto_brightness"] = display::matrix::dimming_enable;
  JsonObject sleep = display["sleep"].to<JsonObject>();
  sleep["enable"] = application::sleep::enable;
  sleep["start"] = application::sleep::start;
  sleep["end"] = application::sleep::end;
  sleep["active"] = _sleep.inTimeFrame();
  sleep["deep"] = application::sleep::deep;
  sleep["deep_available"] = deepSleepAvailable();
  JsonObject colour = display["colour"].to<JsonObject>();
  colour["r"] = application::clock::colour_r;
  colour["g"] = application::clock::colour_g;
  colour["b"] = application::clock::colour_b;

  JsonObject climate = state["climate"].to<JsonObject>();
  climate["connected"] = _climate != nullptr;
  if (_climate) {
    climate["model"] = _climate->name();
    climate["responding"] = _climate->responding();
    if (_climate->responding()) {
      climate["temperature"] = _climate->temperature();
      climate["humidity"] = _climate->humidity();
    }
  }

  JsonObject light = state["light"].to<JsonObject>();
  light["connected"] = _light != nullptr;
  if (_light) {
    light["model"] = _light->name();
    light["responding"] = _light->responding();
    if (_light->responding()) light["lux"] = _light->lux();
  }

  JsonObject rtc = state["rtc"].to<JsonObject>();
  rtc["connected"] = _rtc != nullptr;
  if (_rtc) {
    rtc["model"] = _rtc->name();
    rtc["responding"] = _rtc->responding();
    rtc["valid"] = _rtc->valid();
    rtc["battery_low"] = _rtc->lostAtPowerOn();
    float temperature = _rtc->temperature();
    if (!isnan(temperature)) rtc["temperature"] = temperature;
  }

  JsonObject sd = state["sd"].to<JsonObject>();
  sd["available"] = _sd->available();
  sd["gif_count"] = _sd->available() ? _sd->gifCount() : 0;
  sd["random"] = storage::sd::play_random;
  if (_sd->available()) {
    sd["speed_mhz"] = storage::sd::mounted_speed_mhz;
    // Takes effect after a reboot, or fell back to the default
    sd["configured_speed_mhz"] = storage::sd::speed_mhz;
  }

  JsonObject mqtt = state["mqtt"].to<JsonObject>();
  mqtt["enabled"] = network::mqtt::enable;
  mqtt["connected"] = _mqtt && _mqtt->connected();
  mqtt["tls"] = network::mqtt::tls;
  if (_mqtt && network::mqtt::tls) {
    mqtt["trust"] = _mqtt->trustDescription();
    mqtt["client_certificate"] = _mqtt->clientCertificate();
    mqtt["tls_error"] = _mqtt->tlsError();
  }

  JsonObject update = state["update"].to<JsonObject>();
  update["installed"] = update::ota::Ota::installedVersion();
  update["checked"] = _ota.checked();
  update["available"] = _ota.updateAvailable();
  if (_ota.checked()) {
    update["latest"] = _ota.latest().version;
    update["release_url"] = _ota.latest().release_url;
    update["release_summary"] = _ota.latest().release_summary;
  }
  update["installing"] = _ota.installing() || _ota.installRequested();
  update["progress"] = _ota.progress();
  update["auto"] = update::ota::auto_install;
  update["verify"] = update::ota::verify;
  update["allow_http"] = update::ota::allow_http;
}

/**
 * Function used to turn the matrix off and on according to the sleep
 * schedule. Only the matrix sleeps, the network stays connected so the
 * device can still be controlled, e.g. using MQTT.
 */
void SystemController::updateSleep() {
  int16_t minutes = -1;
  // Without a known time the schedule is inactive
  if (_clock && _clock->synced()) {
    time_t now = time(nullptr);
    struct tm local;
    localtime_r(&now, &local);
    minutes = local.tm_hour * 60 + local.tm_min;
  }
  using Action = application::sleep::Schedule::Action;
  // The whole device sleeps even with the matrix turned off, it boots up
  // fresh afterwards
  bool deep = application::sleep::deep && deepSleepAvailable();
  Action action =
      _sleep.update(minutes, display::matrix::Matrix::isOn() || deep);
  if (action == Action::NONE) return;
  if (action == Action::SLEEP && deep) enterDeepSleep();
  if (action == Action::SLEEP && application::sleep::deep) {
    Serial.println(
        "Sleep: Deep sleep needs a working real time clock, only "
        "turning the matrix off");
  }
  bool on = action == Action::WAKE;
  Serial.printf(on ? "Sleep: Waking up, turned the matrix on\r\n"
                   : "Sleep: Turned the matrix off until %s\r\n",
                application::sleep::end.c_str());
  display::matrix::Matrix::setPower(on);
  if (_mqtt) _mqtt->publishLightState();
}

/**
 * Function used to check if deep sleep can be used, it needs the RTC to
 * keep the time while sleeping and to check it after waking up
 */
bool SystemController::deepSleepAvailable() const {
  return _rtc && _rtc->responding() && _rtc->valid();
}

/**
 * Function used to put the whole device into deep sleep until the end of
 * the time frame. It is unreachable until then, power cycling wakes it up.
 */
void SystemController::enterDeepSleep() {
  uint16_t end_minutes = 0;
  application::sleep::parseTime(application::sleep::end, end_minutes);
  time_t now = time(nullptr);
  // The end in local time today or tomorrow, mktime applies daylight
  // saving time changes in between
  time_t until = 0;
  for (int days = 0; days <= 1 && until <= now; days++) {
    struct tm local;
    localtime_r(&now, &local);
    local.tm_mday += days;
    local.tm_hour = end_minutes / 60;
    local.tm_min = end_minutes % 60;
    local.tm_sec = 0;
    local.tm_isdst = -1;
    until = mktime(&local);
  }

  Serial.printf(
      "Sleep: Entering deep sleep until %s, the device is unreachable until "
      "then. Power cycle it to wake it up early.\r\n",
      application::sleep::end.c_str());
  // Shown for a moment, so the dark matrix isn't mistaken for a failure.
  // The renderer stops first, so it doesn't draw over the notice.
  _render_paused = true;
  // Saved before locking the matrix, the renderer locks the SD card first
  // and the matrix second, the other order could deadlock
  if (_config_dirty) storage::configuration::Configuration::save();
  if (_mqtt) _mqtt->goOffline();
  display::matrix::Matrix::Lock matrix_lock;
  display::matrix::Matrix::setPower(true);
  display::matrix::Matrix::printLines(
      {"Deep sleep", String("until ") + application::sleep::end.c_str()});
  delay(NOTICE_MS);
  int8_t held_pin = display::matrix::Matrix::prepareDeepSleep();
  controller::deep_sleep::DeepSleep::enter(until, now, held_pin);
}

/**
 * Function used to turn the matrix on or off on request, which takes
 * precedence over the sleep schedule until its time frame starts or ends
 */
void SystemController::setPowerManually(bool on) {
  _sleep.manualPowerChange();
  display::matrix::Matrix::setPower(on);
}

/**
 * Function used to restart the device after a short delay, which allows
 * sending the response to the request that caused it
 */
void SystemController::requestRestart() {
  _restart_requested = true;
  _restart_requested_at = millis();
}

/**
 * Function used for loading and displaying the given GIF file, runs in the
 * renderer. The SD card and the matrix are only locked while a frame is
 * decoded and drawn, not while it is shown.
 */
bool SystemController::displayGif(const String& filename) {
  {
    storage::sd::Sd::Lock sd_lock;
    if (!_gif.open(filename.c_str(), storage::sd::Sd::openGifFile,
                   storage::sd::Sd::closeGifFile, storage::sd::Sd::readGifFile,
                   storage::sd::Sd::seekGifFile,
                   display::matrix::Matrix::drawGif)) {
      Serial.println("SystemController: Failed to read GIF!");
      return false;
    }
  }
  display::matrix::Matrix::clearScreen();
  // A restarted matrix lost the previous frames, the GIF stops then
  uint32_t generation = display::matrix::Matrix::generation;
  // No frame can be shown quicker than the panel shows a picture
  uint32_t min_frame_ms = display::matrix::Matrix::showMs();
  // Stops as soon as the matrix gets turned off or an update is requested
  while (keepRendering()) {
    uint32_t started = millis();
    int frame_ms = 0;
    int result;
    {
      storage::sd::Sd::Lock sd_lock;
      display::matrix::Matrix::Lock matrix_lock;
      // Checked again with the matrix locked, the system task may have
      // drawn a screen in the meantime that has to stay, e.g. the update
      result =
          keepRendering() && generation == display::matrix::Matrix::generation
              ? _gif.playFrame(false, &frame_ms)
              : -1;
      if (result >= 0) display::matrix::Matrix::show();
    }
    if (result < 0) break;
    _rendered_frames++;
    // Shows the frame for the rest of its duration, a frame that took
    // longer to decode and draw is shown late, which is visible stutter.
    // Frames shorter than the panel needs to show a picture are due once it
    // could have, they are played as fast as possible.
    uint32_t elapsed = millis() - started;
    uint32_t due = std::max(static_cast<uint32_t>(frame_ms), min_frame_ms);
    if (frame_ms > 0 && elapsed > due + LATE_FRAME_TOLERANCE_MS) {
      uint32_t late = elapsed - due;
      _late_frames++;
      if (late > _max_late_ms) _max_late_ms = late;
    }
    // Always yields, so other tasks on this core get to run
    delay(elapsed < static_cast<uint32_t>(frame_ms) ? frame_ms - elapsed : 1);
    if (result == 0) break;
  }
  storage::sd::Sd::Lock sd_lock;
  _gif.close();
  return true;
}

/**
 * Function used to show the time or the date, redrawn whenever it changes,
 * e.g. a new minute, as well as after a change of the colour or the font
 * or a restart of the matrix. Returns early if the rendering should stop.
 *
 * @return true if it was drawn, false if skipped (0 seconds) or stopped
 *
 * @param seconds How long to show it, read while showing so changes apply
 * @param format Returns the format of the time or date, "--:--" is shown
 *               while the time is unknown
 * @param print Draws the text on the matrix, sized for the format
 */
bool SystemController::show(const uint16_t& seconds, std::string (*format)(),
                            void (*print)(const String&, const char*)) {
  uint32_t start = millis();
  String shown;
  std::string shown_format;
  uint32_t shown_colour = 0;
  uint32_t shown_generation = 0;
  uint32_t shown_fonts = 0;
  bool drawn = false;
  while (keepRendering() && millis() - start < seconds * 1000UL) {
    std::string current_format = format();
    bool synced = _clock->synced();
    String text = String("--:--");
    if (synced) {
      time_t now = time(nullptr);
      struct tm local;
      localtime_r(&now, &local);
      text = application::clock::time_format::apply(current_format.c_str(),
                                                    local);
    }
    uint32_t colour = application::clock::colour_r << 16 |
                      application::clock::colour_g << 8 |
                      application::clock::colour_b;
    uint32_t generation = display::matrix::Matrix::generation;
    uint32_t fonts = display::fonts::generation;
    // The format also sets the size, e.g. %-d and %d may show the same
    if (!drawn || text != shown || current_format != shown_format ||
        colour != shown_colour ||
        generation != shown_generation || fonts != shown_fonts) {
      // Checked again with the matrix locked, see displayGif
      display::matrix::Matrix::Lock matrix_lock;
      if (!keepRendering()) return drawn;
      print(text, synced ? current_format.c_str() : nullptr);
      shown = text;
      shown_format = current_format;
      shown_colour = colour;
      shown_generation = generation;
      shown_fonts = fonts;
      drawn = true;
    }
    delay(SHOW_REFRESH_MS);
  }
  return drawn;
}

/**
 * Function used to check if the applications should keep rendering,
 * they stop if the matrix is turned off, an update is requested or
 * installing, the Wi-Fi setup portal is open or the system task paused them
 */
bool SystemController::keepRendering() {
  // The setup screen of the Wi-Fi portal stays visible while it is open
  if (display::matrix::Matrix::testPattern()) return false;
  return display::matrix::Matrix::isOn() && !_ota.installRequested() &&
         !_ota.installing() && !_wifi->portalActive() && !_render_paused;
}

/**
 * Function used for running the applications, the clock, the date and the
 * GIFs. Runs in the renderer task on its own core, so the system parts
 * running on the other core don't make it stutter.
 */
void SystemController::applicationLoop() {
  if (!keepRendering()) {
    // Another screen may replace the cleared one meanwhile, e.g. the setup
    // portal, so it is cleared again if there is still nothing to show
    _render_blank = false;
    // Avoid spinning while nothing is rendered, e.g. with the matrix off
    delay(10);
    return;
  }

  // Screens shown for 0 seconds are skipped
  bool drawn = show(application::clock::show_time_s,
                    application::clock::time_format::time,
                    display::matrix::Matrix::printClock);
  // Until the time is synced, e.g. without network, no date is shown
  if (_clock->synced()) {
    drawn |= show(application::clock::show_date_s,
                  application::clock::time_format::date,
                  display::matrix::Matrix::printDate);
  }
  // GIFs are only available with a SD card
  if (keepRendering() && _sd->available() && _sd->gifCount() != 0) {
    String filename;
    bool found;
    {
      // Reads the GIF index on the card
      storage::sd::Sd::Lock sd_lock;
      found = _sd->next(filename);
      // Only happens in order, start over with the first GIF
      if (!found) _sd->resetIterator();
    }
    if (found) drawn |= displayGif(filename);
  }
  if (drawn) {
    _render_blank = false;
    return;
  }
  // Nothing to show, the last screen would stay on the matrix otherwise
  if (!_render_blank) {
    display::matrix::Matrix::Lock matrix_lock;
    if (!keepRendering()) return;
    display::matrix::Matrix::clearScreen();
    _render_blank = true;
  }
  // Avoid spinning, a changed setting or a new GIF is picked up soon
  delay(SHOW_REFRESH_MS);
}

/**
 * Function used to start the renderer and the system task, each on its
 * own core. The renderer gets the application core, the system task runs
 * next to the Wi-Fi on the protocol core.
 */
void SystemController::start() {
  {
    // Booting left the SPI bus of the SD card reserved for this task, which
    // ends now. Releasing the lock hands the bus back.
    storage::sd::Sd::Lock sd_lock;
  }
  xTaskCreatePinnedToCore(
      [](void* controller) {
        for (;;) static_cast<SystemController*>(controller)->applicationLoop();
      },
      "renderer", RENDERER_STACK_SIZE, this, RENDERER_PRIORITY, nullptr,
      RENDERER_CORE);
  xTaskCreatePinnedToCore(
      [](void* controller) {
        for (;;) {
          static_cast<SystemController*>(controller)->systemLoop();
          // The task watchdog checks that the idle task of this core runs
          delay(SYSTEM_LOOP_DELAY_MS);
        }
      },
      "system", SYSTEM_STACK_SIZE, this, SYSTEM_PRIORITY, nullptr, SYSTEM_CORE);
  controller::memory::trace("renderer and system tasks");
}

/**
 * Function used for running the system parts of the device
 */
void SystemController::systemLoop() {
  // The renderer stops for the installation, which restarts on success
  if (_ota.installRequested()) runUpdate();
  if (millis() - _sleep_checked_at >= SLEEP_CHECK_INTERVAL_MS) {
    _sleep_checked_at = millis();
    updateSleep();
  }
  if (_cli) _cli->loop();
  if (_wifi) _wifi->loop();
  if (_mqtt) _mqtt->loop();
  if (_web) {
    _web->loop(WiFi.status() == WL_CONNECTED && !_wifi->portalActive());
  }
  if (_light && _light->loop()) {
    display::matrix::Matrix::setAmbientLevel(_light->level());
    if (_mqtt) _mqtt->publishIlluminance();
  }
  if (_rtc && _rtc->loop() && _mqtt) _mqtt->publishRtcTemperature();
  if (_climate && _climate->loop() && _mqtt) _mqtt->publishClimate();
  if (_clock && _clock->loop() && _mqtt) _mqtt->publishTimeSource();

  if (_config_dirty && millis() - _config_changed_at >= SAVE_DELAY_MS) {
    _config_dirty = false;
    storage::configuration::Configuration::save();
  }

  if (_matrix_restart_requested &&
      millis() - _matrix_changed_at >= MATRIX_RESTART_DELAY_MS) {
    _matrix_restart_requested = false;
    display::matrix::Matrix::begin();
  }

  // A new firmware is confirmed once it reached the network,
  // otherwise it gets rolled back after a timeout
  if (update::ota::Ota::pendingConfirm() && healthy()) {
    update::ota::Ota::confirm();
  }
  if (_ota.loop() && _mqtt) _mqtt->publishUpdateState();

  if (_restart_requested &&
      millis() - _restart_requested_at >= RESTART_DELAY_MS) {
    if (_config_dirty) storage::configuration::Configuration::save();
    Serial.println("SystemController: Restarting...");
    ESP.restart();
  }
}

/**
 * Function used to check if the device is fully operational
 */
bool SystemController::healthy() {
  if (WiFi.status() != WL_CONNECTED) return false;
  return !_mqtt || _mqtt->connected();
}

/**
 * Function used to install a requested update, runs from the main loop
 * after the applications stopped rendering. Restarts on success.
 */
void SystemController::runUpdate() {
  // Write pending configuration changes, they would be lost on restart
  if (_config_dirty) {
    _config_dirty = false;
    storage::configuration::Configuration::save();
  }

  int8_t last_published = -1;
  display::matrix::Matrix::printUpdateProgress(0);
  if (_mqtt) _mqtt->publishUpdateState();

  bool ok = _ota.install([this, &last_published](uint8_t percent) {
    display::matrix::Matrix::printUpdateProgress(percent);
    // Throttle the MQTT updates, publishing also keeps the connection alive
    if (_mqtt && percent - last_published >= 5) {
      last_published = percent;
      _mqtt->publishUpdateState();
    }
  });

  if (ok) {
    Serial.println("SystemController: Restarting into the new firmware...");
    delay(500);
    ESP.restart();
  }
  // Report the failed installation and resume the applications
  if (_mqtt) _mqtt->publishUpdateState();
  display::matrix::Matrix::clearScreen();
}
