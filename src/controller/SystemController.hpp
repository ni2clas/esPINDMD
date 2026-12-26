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

#include <atomic>
#include <string>

#include "application/Clock.hpp"
#include "application/TimeFormat.hpp"
#include "application/Sleep.hpp"
#include "bus/I2c.hpp"
#include "cli/Cli.hpp"
#include "controller/Action.hpp"
#include "controller/DeepSleep.hpp"
#include "display/Matrix.hpp"
#include "network/Auth.hpp"
#include "network/Certificate.hpp"
#include "network/Mqtt.hpp"
#include "network/TrustStore.hpp"
#include "network/Web.hpp"
#include "network/Wifi.hpp"
#include "rtc/Rtc.hpp"
#include "sensor/LightSensor.hpp"
#include "sensor/Shtc3.hpp"
#include "storage/Configuration.hpp"
#include "storage/Sd.hpp"
#include "update/Ota.hpp"

// Interval for checking if the shown time or date changed
constexpr uint32_t SHOW_REFRESH_MS = 50;
// Time without further changes before the configuration gets saved
constexpr uint32_t SAVE_DELAY_MS = 5000;
// Number of indexed GIFs between two updates of the progress on the matrix
constexpr uint32_t INDEX_PROGRESS_STEP = 10;
// Time notices, e.g. a missing SD card, are shown on boot
constexpr uint32_t NOTICE_MS = 3000;
// Interval of checking the sleep schedule
constexpr uint32_t SLEEP_CHECK_INTERVAL_MS = 1000;

// The renderer (clock, date and GIFs) and the system parts (network, menu,
// sensors, ...) run in their own tasks on separate cores, so e.g. a TLS
// handshake of the web interface doesn't make the GIFs stutter. A dual
// core ESP32 is required.
#if CONFIG_FREERTOS_UNICORE
#error "esPINDMD needs a dual core ESP32, e.g. the ESP32 or the ESP32-S3"
#endif
constexpr BaseType_t RENDERER_CORE = 1;
constexpr BaseType_t SYSTEM_CORE = 0;
// The renderer only competes with the idle task on its core
constexpr UBaseType_t RENDERER_PRIORITY = 2;
// Below the Wi-Fi and network tasks on the same core
constexpr UBaseType_t SYSTEM_PRIORITY = 1;
constexpr uint32_t RENDERER_STACK_SIZE = 8192;
// TLS handshakes of MQTT and the update check run on this stack
constexpr uint32_t SYSTEM_STACK_SIZE = 12288;
constexpr uint32_t SYSTEM_LOOP_DELAY_MS = 2;
// GIF frames shown later than this after they were due are counted as late
constexpr uint32_t LATE_FRAME_TOLERANCE_MS = 5;
// Delay before restarting, so pending responses and messages get out
constexpr uint32_t RESTART_DELAY_MS = 1000;
// Time after the last change of a matrix setting until the driver restarts,
// so changing several of them at once restarts it only once
constexpr uint32_t MATRIX_RESTART_DELAY_MS = 1000;

class SystemController {
 private:
  // Hardware components
  std::unique_ptr<storage::sd::Sd> _sd;
  std::unique_ptr<network::wifi::Wifi> _wifi;
  // Optional, only set if a light sensor was found
  std::unique_ptr<sensor::light::LightSensor> _light;
  // Optional, only set if a real time clock was found
  std::unique_ptr<rtc::Rtc> _rtc;
  // Optional, only set if the board has an onboard SHTC3
  std::unique_ptr<sensor::climate::Shtc3> _climate;
  // Software components
  std::unique_ptr<application::clock::Clock> _clock;
  std::unique_ptr<network::mqtt::Mqtt> _mqtt;
  std::unique_ptr<cli::Cli> _cli;
  std::unique_ptr<network::web::Web> _web;
  update::ota::Ota _ota;
  AnimatedGIF _gif;
  // Pending configuration changes
  bool _config_dirty = false;
  uint32_t _config_changed_at = 0;
  bool _restart_requested = false;
  // Matrix settings changed, the driver restarts once they stop changing
  bool _matrix_restart_requested = false;
  uint32_t _matrix_changed_at = 0;
  // Set by the system task to stop the renderer, e.g. before a deep sleep
  std::atomic<bool> _render_paused{false};
  // The renderer cleared the matrix as nothing is shown, e.g. the time and
  // the date are skipped and there are no GIFs. Only used by the renderer.
  bool _render_blank = false;
  // Statistics of the renderer, frames taking longer than their duration
  // to decode and draw are late, which shows as stutter
  std::atomic<uint32_t> _rendered_frames{0};
  std::atomic<uint32_t> _late_frames{0};
  std::atomic<uint32_t> _max_late_ms{0};
  uint32_t _restart_requested_at = 0;
  application::sleep::Schedule _sleep;
  uint32_t _sleep_checked_at = 0;

  bool displayGif(const String& filename);
  bool show(const uint16_t& seconds, std::string (*format)(),
            void (*print)(const String&, const char*));
  bool keepRendering();
  void runUpdate();
  void setupI2c();
  void createSdStructure();
  std::vector<controller::Action> createActions();
  void addClockActions(std::vector<controller::Action>& actions);
  void onSettingChanged(const storage::settings::Setting& setting);
  storage::settings::Unavailable unavailable(
      const storage::settings::Setting& setting);
  static storage::settings::Dependency dependency(
      const storage::settings::Setting& setting);
  void printDeviceInfo();
  void fillState(JsonObject state);
  void requestRestart();
  void updateSleep();
  bool deepSleepAvailable() const;
  [[noreturn]] void enterDeepSleep();
  void setPowerManually(bool on);
  void setupMqtt();
  void setupCli();
  void setupWeb();
  void showPortalScreen();
  bool healthy();

 public:
  void begin();
  // Starts the renderer and the system task, after begin()
  void start();
  void applicationLoop();
  void systemLoop();
};
