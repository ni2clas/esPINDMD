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
#include <ArduinoJson.h>
#include <esp_http_server.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "controller/Action.hpp"
#include "network/Certificate.hpp"
#include "storage/Settings.hpp"

namespace network::web {

constexpr uint16_t HTTPS_PORT = 443;
// Only redirects to HTTPS
constexpr uint16_t HTTP_PORT = 80;
// Each TLS connection needs about 40KB of heap, browsers open several in
// parallel and the least recently used one is closed when all are in use
constexpr uint16_t MAX_HTTPS_CONNECTIONS = 3;
constexpr uint16_t MAX_HTTP_CONNECTIONS = 2;
// The TLS handshake and checking the password hash run on this stack
constexpr size_t HTTPS_STACK_SIZE = 12288;
constexpr size_t HTTP_STACK_SIZE = 4096;
// The core of the system task, the other core is reserved for rendering
constexpr BaseType_t SERVER_CORE = 0;
constexpr size_t MAX_BODY_LENGTH = 4096;
// Imported certificates: a certificate with its chain and a key, each up to
// the size of a certificate file, escaped in JSON
constexpr size_t MAX_CERTIFICATE_BODY_LENGTH = 40960;
constexpr const char* CERTIFICATES_PATH = "/api/certificates";
// Renders a text in a font like the matrix shows it, for the preview of the
// font settings
constexpr const char* FONT_PREVIEW_PATH = "/api/fonts/preview";
constexpr size_t MAX_PREVIEW_TEXT_LENGTH = 32;
// Requests are handled by the main loop, which is blocked while installing
// an update. Requests are answered with 503 if it does not respond in time.
constexpr uint32_t REQUEST_TIMEOUT_MS = 10000;
// Requests changing something need this header, which browsers do not send
// cross-origin without a CORS preflight, protecting against CSRF
constexpr const char* CSRF_HEADER = "X-esPINDMD";
constexpr const char* SESSION_COOKIE = "espindmd_session";

struct Handlers {
  // Fills the state of the device shown on the status page
  std::function<void(JsonObject state)> get_state;
  // Invoked after a setting was changed, same as for the serial menu
  std::function<void(const storage::settings::Setting&)> on_change;
  std::function<void(bool on)> on_power;
  std::function<void()> on_reboot;
  // Why a setting can't be changed, e.g. missing hardware
  storage::settings::UnavailableCheck unavailable;
  // Setting a setting only takes effect with, followed live by the page
  storage::settings::DependencyCheck dependency;
  // Shown greyed out in empty text fields, e.g. the value used instead,
  // empty for none
  std::function<std::string(const storage::settings::Setting&)> placeholder;
};

/**
 * Web interface for configuring the device and showing its state, only
 * served using HTTPS with a self-signed certificate generated on the
 * device. The page itself is embedded into the firmware, all data is
 * exchanged as JSON:
 *
 *  GET  /api/session   Whether logged in and the password has to be changed
 *  POST /api/login     {"username": "...", "password": "..."}
 *  POST /api/logout
 *  POST /api/password  {"password": "..."}, changes the password
 *  GET  /api/state     State of the device
 *  GET  /api/settings  All settings with their value, range and description
 *  POST /api/settings  {"path": value, ...}, applied and saved
 *  GET  /api/actions   Available actions
 *  POST /api/action    {"path": "...", "input": "..."}
 *  POST /api/power     {"on": true}
 *  POST /api/reboot
 *  GET  /api/certificates         The certificates on the SD card
 *  POST /api/certificates         {"slot": "...", "certificate": "...",
 *                                  "key": "..."}, imports them
 *  POST /api/certificates/remove  {"slot": "..."}
 *
 * All but the first three need a session created by logging in. Until the
 * default password was changed, a session can only change the password.
 *
 * The server runs in its own task. It checks the session and hands the
 * request over to loop(), so the device is only changed by the main loop.
 */
class Web {
 private:
  /**
   * A request handed over from the server task to the main loop
   */
  struct Job {
    enum class State { IDLE, PENDING, RUNNING, DONE, ABANDONED };
    State state = State::IDLE;
    httpd_method_t method = HTTP_GET;
    std::string path;
    std::string body;
    int status = 0;
    std::string response;
  };

  Handlers _handlers;
  std::vector<controller::Action> _actions;
  std::string _hostname;
  certificate::Certificate _certificate;
  httpd_handle_t _https = nullptr;
  httpd_handle_t _http = nullptr;
  bool _started = false;
  bool _failed = false;
  bool _reboot_required = false;
  // Certificates imported or removed since the boot, one bit per slot,
  // they are only read on boot
  uint8_t _certificates_changed = 0;

  std::mutex _job_lock;
  SemaphoreHandle_t _job_done = nullptr;
  Job _job;

  bool start();
  // Server task
  static esp_err_t onRequest(httpd_req_t* req);
  static esp_err_t onRedirect(httpd_req_t* req);
  esp_err_t handle(httpd_req_t* req);
  esp_err_t handleSession(httpd_req_t* req);
  esp_err_t handleLogin(httpd_req_t* req);
  esp_err_t handleLogout(httpd_req_t* req);
  esp_err_t handleIndex(httpd_req_t* req);
  esp_err_t handleLicenses(httpd_req_t* req);
  esp_err_t dispatch(httpd_req_t* req);
  // Main loop
  void processJob();
  int process(httpd_method_t method, const std::string& path,
              const std::string& body, JsonDocument& response);
  int handleState(JsonDocument& response);
  int handleGetSettings(JsonDocument& response);
  int handleSetSettings(const JsonDocument& body, JsonDocument& response);
  int handleGetActions(JsonDocument& response);
  int handleAction(const JsonDocument& body, JsonDocument& response);
  int handlePower(const JsonDocument& body, JsonDocument& response);
  int handleReboot(JsonDocument& response);
  int handleChangePassword(const JsonDocument& body, JsonDocument& response);
  int handleGetCertificates(JsonDocument& response);
  int handleImportCertificate(const JsonDocument& body, JsonDocument& response);
  int handleRemoveCertificate(const JsonDocument& body, JsonDocument& response);
  int handleFontPreview(const JsonDocument& body, JsonDocument& response);
  bool applySetting(JsonPairConst pair, std::string& error);
  bool apply(storage::settings::Setting& setting, JsonVariantConst value,
             std::string& error);

 public:
  Web(Handlers handlers, std::vector<controller::Action> actions,
      std::string hostname);
  ~Web();
  // Loads the certificate, generating it on the first boot. Called after
  // starting the Wi-Fi, as the random numbers are only truly random while
  // the radio is running. on_generate is invoked before generating, which
  // blocks for a moment.
  void begin(const std::function<void()>& on_generate = nullptr);
  // Starts the server once the network is ready and processes requests
  void loop(bool network_ready);
  bool started() const;
  // SHA-256 fingerprint of the certificate, empty without one
  const std::string& fingerprint() const;
  // Key algorithm of the certificate, e.g. "ECDSA P-256"
  const char* certificateAlgorithm() const;
  bool certificateImported() const;
};

}  // namespace network::web
