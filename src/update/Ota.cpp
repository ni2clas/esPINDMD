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

#include "Ota.hpp"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <psa/crypto.h>

#include <cstdarg>
#include <memory>

#include "controller/Problems.hpp"
#include "network/TrustStore.hpp"
#include "storage/FlashGuard.hpp"

/**
 * Overrides the weak function of the Arduino core, which would otherwise mark
 * a new firmware as valid right on boot. The firmware is confirmed by
 * Ota::confirm() once it is up and running.
 */
extern "C" bool verifyRollbackLater() { return true; }

namespace update::ota {

// Time between retries if checking for a new release failed
constexpr uint32_t RETRY_INTERVAL_MS = 10 * 60 * 1000;

void Ota::begin() {
  Serial.printf("OTA: Running firmware %s for %s\r\n", ESPINDMD_VERSION,
                ESPINDMD_ENV);
  if (pendingConfirm()) {
    Serial.println(
        "OTA: Firmware is not confirmed yet, waiting for it to "
        "connect before confirming");
  }
}

/**
 * Function used to periodically check for new releases and to roll back a
 * firmware that did not get confirmed in time. Needs to be called frequently.
 *
 * @return true if the release information changed
 */
bool Ota::loop() {
  if (pendingConfirm() && millis() > CONFIRM_TIMEOUT_MS) {
    Serial.println("OTA: Firmware was not confirmed in time, rolling back!");
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }

  if (WiFi.status() != WL_CONNECTED) return false;
  if (_attempted) {
    // Only check once per boot if periodic checks are disabled
    if (_checked && check_interval == 0) return false;
    uint32_t delay_ms =
        _checked ? check_interval * 60UL * 60UL * 1000UL : RETRY_INTERVAL_MS;
    if (millis() - _last_check < delay_ms) return false;
  }

  _attempted = true;
  _last_check = millis();
  bool ok = check();
  if (ok && auto_install && updateAvailable()) {
    if (rolledBack()) {
      controller::problems::report(
          INSTALL_PROBLEM,
          "%s was rolled back as it didn't reconnect after the update, it is "
          "not installed automatically again",
          _latest.version.c_str());
    } else {
      Serial.printf("OTA: Installing %s automatically\r\n",
                    _latest.version.c_str());
      requestInstall();
    }
  }
  return ok;
}

/**
 * Function used to download the manifest and read the release for the
 * running board
 *
 * @return true if the manifest was read successfully
 */
bool Ota::check() {
  Serial.printf("OTA: Checking %s\r\n", manifest_url.c_str());
  _error.clear();
  bool ok = get(manifest_url, [this](HTTPClient& http) {
    // Only keep the build of the running board to save memory
    JsonDocument filter;
    filter["version"] = true;
    filter["release_url"] = true;
    filter["release_summary"] = true;
    filter["builds"][ESPINDMD_ENV] = true;

    JsonDocument doc;
    DeserializationError err = deserializeJson(
        doc, http.getString(), DeserializationOption::Filter(filter));
    if (err) {
      fail("Invalid manifest: %s", err.c_str());
      return false;
    }

    JsonVariantConst build = doc["builds"][ESPINDMD_ENV];
    if (!doc["version"].is<const char*>() || !build["url"].is<const char*>() ||
        !build["sha256"].is<const char*>()) {
      fail("The manifest contains no build for %s", ESPINDMD_ENV);
      return false;
    }

    Release release;
    release.version = doc["version"].as<const char*>();
    release.release_url = doc["release_url"] | "";
    release.release_summary = doc["release_summary"] | "";
    release.url = resolve(build["url"].as<const char*>());
    release.sha256 = build["sha256"].as<const char*>();
    release.size = build["size"] | 0;
    _latest = release;
    return true;
  });

  if (ok) {
    _checked = true;
    Serial.printf("OTA: Latest version %s, installed %s\r\n",
                  _latest.version.c_str(), ESPINDMD_VERSION);
    controller::problems::clear(CHECK_PROBLEM);
  } else {
    controller::problems::set(CHECK_PROBLEM,
                              _error.empty() ? "Failed to check" : _error);
  }
  return ok;
}

/**
 * Function used to download and install the latest release. Blocks until
 * the download is finished, the device needs to be restarted afterwards.
 *
 * @param progress Invoked whenever the progress in percent changes
 * @return true if the new firmware was installed
 */
bool Ota::install(const ProgressCallback& progress) {
  if (!updateAvailable()) {
    _install_requested = false;
    Serial.println("OTA: No update available");
    return false;
  }

  Serial.printf("OTA: Installing %s from %s (free heap: %lu bytes)\r\n",
                _latest.version.c_str(), _latest.url.c_str(),
                static_cast<unsigned long>(ESP.getFreeHeap()));
  // Set before the request is cleared, so the renderer never sees neither
  // and draws over the progress
  _installing = true;
  _install_requested = false;
  _progress = 0;
  _error.clear();
  bool ok = get(_latest.url, [this, &progress](HTTPClient& http) {
    return download(http, progress);
  });
  _installing = false;
  _progress = -1;

  if (ok) {
    // If the device later runs a different version, this one was rolled back
    setLastInstalled(_latest.version);
    Serial.println("OTA: Installed the new firmware!");
    controller::problems::clear(INSTALL_PROBLEM);
  } else {
    Serial.println("OTA: Installation failed!");
    controller::problems::set(INSTALL_PROBLEM,
                              "Installing " + _latest.version + " failed" +
                                  (_error.empty() ? "" : ": " + _error));
  }
  return ok;
}

/**
 * Function used to read the version of the last installed firmware
 */
std::string Ota::lastInstalled() {
  Preferences preferences;
  // Opening read only fails if nothing was stored yet
  if (!preferences.begin(NVS_NAMESPACE, true)) return std::string();
  String version = preferences.isKey(NVS_KEY_INSTALLED)
                       ? preferences.getString(NVS_KEY_INSTALLED)
                       : String();
  preferences.end();
  return version.c_str();
}

void Ota::setLastInstalled(const std::string& version) {
  Preferences preferences;
  storage::flash::Guard flash_guard;
  if (!preferences.begin(NVS_NAMESPACE, false)) return;
  preferences.putString(NVS_KEY_INSTALLED, version.c_str());
  preferences.end();
}

/**
 * Function used to log why a check or an installation failed, the last
 * reason is shown in the web interface
 */
void Ota::fail(const char* format, ...) {
  char message[controller::problems::MAX_MESSAGE_LENGTH];
  va_list args;
  va_start(args, format);
  vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  Serial.printf("OTA: %s\r\n", message);
  _error = message;
}

/**
 * Function used to check if the latest release was installed before but is
 * not running, which means it was rolled back. It is not installed
 * automatically again, as it would most likely be rolled back again.
 */
bool Ota::rolledBack() const {
  return _latest.version != ESPINDMD_VERSION &&
         _latest.version == lastInstalled();
}

/**
 * Function used to write the response body into the inactive OTA partition,
 * the firmware is only activated if the SHA256 matches the manifest
 */
bool Ota::download(HTTPClient& http, const ProgressCallback& progress) {
  int length = http.getSize();
  if (length <= 0) {
    fail("The server did not send the firmware size");
    return false;
  }
  if (_latest.size != 0 && static_cast<size_t>(length) != _latest.size) {
    fail("Size mismatch, expected %u got %d bytes", _latest.size, length);
    return false;
  }
  bool begun;
  {
    // Erases the partition, the progress is drawn between the writes
    storage::flash::Guard flash_guard;
    begun = Update.begin(length, U_FLASH);
  }
  if (!begun) {
    fail("%s", Update.errorString());
    return false;
  }

  // PSA Crypto replaced the legacy mbedtls hashing API with mbedtls 4,
  // the ESP32 port uses the hardware SHA accelerator underneath
  psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
  if (psa_crypto_init() != PSA_SUCCESS ||
      psa_hash_setup(&sha, PSA_ALG_SHA_256) != PSA_SUCCESS) {
    fail("Failed to initialize SHA256");
    Update.abort();
    return false;
  }

  auto* stream = http.getStreamPtr();
  uint8_t buffer[1024];
  size_t written = 0;
  uint32_t last_data = millis();
  while (written < static_cast<size_t>(length)) {
    size_t available = stream->available();
    if (available == 0) {
      if (millis() - last_data > DOWNLOAD_TIMEOUT_MS) {
        fail("The download timed out");
        break;
      }
      delay(1);
      continue;
    }

    size_t chunk = std::min(
        {available, sizeof(buffer), static_cast<size_t>(length) - written});
    size_t read = stream->readBytes(buffer, chunk);
    psa_hash_update(&sha, buffer, read);
    size_t stored;
    {
      storage::flash::Guard flash_guard;
      stored = Update.write(buffer, read);
    }
    if (stored != read) {
      fail("%s", Update.errorString());
      break;
    }
    written += read;
    last_data = millis();

    int8_t percent = written * 100 / length;
    if (percent != _progress) {
      _progress = percent;
      if (percent % 10 == 0) Serial.printf("OTA: %d%%\r\n", percent);
      if (progress) progress(percent);
    }
  }

  uint8_t digest[PSA_HASH_LENGTH(PSA_ALG_SHA_256)];
  size_t digest_length = 0;
  psa_status_t status =
      psa_hash_finish(&sha, digest, sizeof(digest), &digest_length);
  psa_hash_abort(&sha);

  if (written != static_cast<size_t>(length)) {
    Update.abort();
    return false;
  }
  if (status != PSA_SUCCESS || digest_length != sizeof(digest)) {
    fail("Failed to compute SHA256");
    Update.abort();
    return false;
  }

  char hex[sizeof(digest) * 2 + 1];
  for (size_t i = 0; i < sizeof(digest); i++) {
    sprintf(hex + i * 2, "%02x", digest[i]);
  }
  if (strcasecmp(hex, _latest.sha256.c_str()) != 0) {
    fail("SHA256 mismatch, expected %s got %s", _latest.sha256.c_str(), hex);
    Update.abort();
    return false;
  }

  // Validates the image and sets it as the boot partition
  bool ended;
  {
    storage::flash::Guard flash_guard;
    ended = Update.end();
  }
  if (!ended) {
    fail("%s", Update.errorString());
    return false;
  }
  return true;
}

/**
 * Function used to send a GET request, uses TLS for https URLs.
 * Redirects are followed, as GitHub redirects release downloads.
 *
 * Unencrypted http URLs are only used if allowed. With verification
 * enabled, https servers have to present a certificate of a public CA or
 * of the own CA of the device.
 * The manifest contains the hash of the firmware, so the verification is
 * what keeps others from providing their own firmware.
 *
 * @param handler Invoked with the response if the request succeeded
 */
bool Ota::get(const std::string& url,
              const std::function<bool(HTTPClient&)>& handler) {
  using network::trust::Source;
  using network::trust::TrustStore;
  bool https = url.rfind("https://", 0) == 0;
  if (!https) {
    if (!allow_http) {
      fail(
          "Refusing the unencrypted URL %s, use https or enable "
          "update/allow_http",
          url.c_str());
      return false;
    }
    // Plain http has no certificate to check
    Serial.printf("OTA: Using the unencrypted URL %s, it is not verified\r\n",
                  url.c_str());
    WiFiClient client;
    return request(client, url, handler);
  }

  if (!verify) {
    Serial.println(
        "OTA: Certificate verification is disabled, the https server is "
        "not verified");
    WiFiClientSecure client;
    client.setInsecure();
    return request(client, url, handler);
  }

  // The public CAs first, as releases are downloaded from GitHub
  const Source sources[] = {Source::PUBLIC, Source::OWN};
  size_t count = TrustStore::hasOwnCa() ? 2 : 1;
  for (size_t i = 0; i < count; i++) {
    WiFiClientSecure client;
    TrustStore::apply(client, sources[i]);
    if (request(client, url, handler)) return true;
    if (i + 1 >= count || !TrustStore::verificationFailed(client)) break;
    Serial.printf("OTA: The server is not trusted by the %s, trying the %s\r\n",
                  TrustStore::name(sources[i]),
                  TrustStore::name(sources[i + 1]));
  }
  return false;
}

/**
 * Function used to send a GET request using the given client
 */
bool Ota::request(WiFiClient& client, const std::string& url,
                  const std::function<bool(HTTPClient&)>& handler) {
  HTTPClient http;
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(DOWNLOAD_TIMEOUT_MS);
  http.setUserAgent("esPINDMD/" ESPINDMD_VERSION);
  if (!http.begin(client, url.c_str())) {
    fail("Invalid URL %s", url.c_str());
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    fail("Request to %s failed: %d %s", url.c_str(), code,
         code < 0 ? http.errorToString(code).c_str() : "");
    http.end();
    return false;
  }

  bool ok = handler(http);
  http.end();
  return ok;
}

/**
 * Function used to resolve URLs relative to the manifest, so the release
 * files can be served from any webserver without changing the manifest
 */
std::string Ota::resolve(const std::string& url) const {
  if (url.find("://") != std::string::npos) return url;

  if (!url.empty() && url[0] == '/') {
    size_t scheme_end = manifest_url.find("://");
    size_t host_end = manifest_url.find(
        '/', scheme_end == std::string::npos ? 0 : scheme_end + 3);
    return manifest_url.substr(0, host_end) + url;
  }
  return manifest_url.substr(0, manifest_url.rfind('/') + 1) + url;
}

bool Ota::updateAvailable() const {
  return _checked && _latest.version != ESPINDMD_VERSION;
}

/**
 * Function used to request an installation, which is executed by the
 * SystemController outside of the MQTT callback
 */
void Ota::requestInstall() {
  if (updateAvailable()) {
    _install_requested = true;
  } else {
    Serial.println("OTA: Ignoring install request, no update available");
  }
}

bool Ota::installRequested() const { return _install_requested; }

bool Ota::installing() const { return _installing; }

int8_t Ota::progress() const { return _progress; }

const Release& Ota::latest() const { return _latest; }

bool Ota::checked() const { return _checked; }

const char* Ota::installedVersion() { return ESPINDMD_VERSION; }

/**
 * Function used to check if the running firmware still needs to be confirmed
 */
// Cached confirmation state of the running firmware, -1 if not read yet.
// Reading it from the flash on every loop would be wasteful.
static int8_t pending = -1;

bool Ota::pendingConfirm() {
  if (pending < 0) {
    esp_ota_img_states_t state;
    pending = esp_ota_get_state_partition(esp_ota_get_running_partition(),
                                          &state) == ESP_OK &&
              state == ESP_OTA_IMG_PENDING_VERIFY;
  }
  return pending == 1;
}

/**
 * Function used to mark the running firmware as valid, which cancels the
 * rollback to the previous firmware
 */
void Ota::confirm() {
  if (!pendingConfirm()) return;
  storage::flash::Guard flash_guard;
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
    pending = 0;
    Serial.println("OTA: Confirmed the running firmware");
  }
}

}  // namespace update::ota
