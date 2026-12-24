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

#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <functional>
#include <optional>
#include <string>

#include "network/CertificateFiles.hpp"
#include "network/TrustStore.hpp"

namespace network::mqtt {

inline bool enable = false;
inline std::string server = "mqtt.example.org";
inline uint16_t port = 1883;
inline std::string username = "";
// Password as entered in the configuration file, the menu or the web
// interface. The broker needs the password itself, so it can't be hashed.
// It is moved to stored_password right away, which is only kept in the
// internal flash and never written to the configuration file.
inline std::string password = "";
inline std::string stored_password = "";
inline std::string client_id = "";

// Moves the entered password to stored_password, true if it changed
bool consumePassword();
// Node id of the device, e.g. espindmd_a1b2c3d4e5f6, also used as client id
// while client_id is empty
std::string nodeId();
// Connect using TLS (MQTTS)
inline bool tls = false;

// Certificates for TLS on the SD card, the directory is created on boot.
// With ca.crt, the broker has to present a certificate issued by this CA,
// e.g. for brokers using an own CA. Without it, the public CAs built into
// the firmware and the own CA of the device (/certs/ca.crt) are used.
// client.crt and client.key are optional and authenticate the device to the
// broker. client.key is encrypted with the device key on boot and replaced by
// client.key.enc.
constexpr const char* CERTIFICATE_DIRECTORY = "/certs/mqtt";
// Title of problems shown in the web interface, e.g. a failed connection
constexpr const char* PROBLEM = "MQTT";
constexpr const char* CA_CERTIFICATE_PATH = "/certs/mqtt/ca.crt";
constexpr const char* CLIENT_CERTIFICATE_PATH = "/certs/mqtt/client.crt";
constexpr const char* CLIENT_KEY_PATH = "/certs/mqtt/client.key";
constexpr const char* CLIENT_SEALED_KEY_PATH = "/certs/mqtt/client.key.enc";
constexpr const char* CERTIFICATE_README_PATH = "/certs/mqtt/README.txt";
// The files of the CA and of the client certificate, also written by the
// import of the web interface
constexpr certificate_files::Files CA_FILES = {
    PROBLEM, CERTIFICATE_DIRECTORY, CA_CERTIFICATE_PATH, nullptr, nullptr};
constexpr certificate_files::Files CLIENT_FILES = {
    PROBLEM, CERTIFICATE_DIRECTORY, CLIENT_CERTIFICATE_PATH, CLIENT_KEY_PATH,
    CLIENT_SEALED_KEY_PATH};
// The default of 120s would block the device for that long if the broker
// stalls the handshake
constexpr uint32_t TLS_HANDSHAKE_TIMEOUT_S = 10;
constexpr uint16_t DEFAULT_PORT = 1883;
constexpr uint16_t DEFAULT_TLS_PORT = 8883;

// Home Assistant discovery prefix
constexpr const char* DISCOVERY_PREFIX = "homeassistant";
// Minimum time between two reconnection attempts
constexpr uint32_t RECONNECT_INTERVAL_MS = 5000;
// The interval doubles after every failed attempt up to this maximum, as
// every attempt blocks while the broker is unreachable
constexpr uint32_t MAX_RECONNECT_INTERVAL_MS = 5 * 60 * 1000;
// Discovery payloads exceed the default PubSubClient buffer of 256 bytes
constexpr size_t BUFFER_SIZE = 1024;
// Payload Home Assistant sends to start an update
constexpr const char* PAYLOAD_INSTALL = "install";
// Limits for publishing the illuminance, it is published if it changed by
// the given fraction, but at most once per minimum and at least once per
// maximum interval
constexpr uint32_t ILLUMINANCE_MIN_INTERVAL_MS = 5000;
constexpr uint32_t ILLUMINANCE_MAX_INTERVAL_MS = 5 * 60 * 1000;
constexpr float ILLUMINANCE_CHANGE = 0.05f;
// The temperature and humidity are published if they changed by at least
// this much, otherwise every few minutes
constexpr float TEMPERATURE_CHANGE = 0.2f;
constexpr float HUMIDITY_CHANGE = 1.0f;
constexpr uint32_t CLIMATE_MAX_INTERVAL_MS = 5 * 60 * 1000;
// Options of the GIF order select
constexpr const char* GIF_ORDER_RANDOM = "Random";
constexpr const char* GIF_ORDER_SEQUENTIAL = "Sequential";
// Options of the time source sensor, matching the names of the clock
constexpr const char* TIME_SOURCES[] = {"None", "RTC", "NTP", "Manual"};

/**
 * Colour of the text shown on the matrix
 */
struct Colour {
  uint8_t r;
  uint8_t g;
  uint8_t b;
};

/**
 * State of the matrix as exposed to Home Assistant
 */
struct LightState {
  bool on;
  uint8_t brightness;
  Colour colour;
};

/**
 * Command received from Home Assistant, fields that were not part of
 * the command are left empty
 */
struct LightCommand {
  std::optional<bool> on;
  std::optional<uint8_t> brightness;
  std::optional<Colour> colour;
};

/**
 * State of the firmware update as exposed to Home Assistant
 */
struct UpdateState {
  std::string installed_version;
  std::string latest_version;
  std::string release_url;
  std::string release_summary;
  bool in_progress;
  // Progress in percent, negative if no update is in progress
  int8_t percentage;
};

/**
 * Sleep schedule as exposed to Home Assistant, times as "HH:MM"
 */
struct SleepState {
  bool enable;
  std::string start;
  std::string end;
};

/**
 * Seconds the time and the date are shown
 */
struct ShowTimes {
  uint16_t time_s;
  uint16_t date_s;
};

/**
 * Temperature and relative humidity of the onboard sensor, NAN while it
 * provides no readings
 */
struct Climate {
  float temperature;
  float humidity;
};

/**
 * Functions used to connect the MQTT component to the rest of the system
 */
struct Handlers {
  std::function<void(const LightCommand&)> on_light_command;
  std::function<LightState()> get_light_state;
  std::function<void()> on_install;
  std::function<UpdateState()> get_update_state;
  // Whether the GIFs are played in random order instead of sequentially
  std::function<void(bool random)> on_gif_order;
  std::function<bool()> get_gif_random;
  // Only set if a light sensor is connected. The illuminance is negative
  // while the sensor provides no readings.
  std::function<float()> get_illuminance;
  std::function<void(bool enable)> on_auto_brightness;
  std::function<bool()> get_auto_brightness;
  // Source of the current time, one of TIME_SOURCES
  std::function<const char*()> get_time_source;
  // Only set if a real time clock is connected. The temperature is NAN
  // while the RTC provides no readings.
  std::function<float()> get_rtc_temperature;
  // Only set if a real time clock is connected. Whether it had lost its
  // time at power on, which points to an empty or missing battery.
  std::function<bool()> get_rtc_battery_low;
  // Only set if the board has a temperature and humidity sensor
  std::function<Climate()> get_climate;
  std::function<SleepState()> get_sleep;
  std::function<void(bool enable)> on_sleep_enable;
  // Returns false if the time is invalid
  std::function<bool(bool start, const std::string& time)> on_sleep_time;
  std::function<ShowTimes()> get_show_times;
  // Returns false if the number of seconds is out of range
  std::function<bool(bool date, int32_t seconds)> on_show_time;
};

/**
 * MQTT component exposing the matrix as a Home Assistant light
 * (JSON schema) with on/off, brightness and text colour support, the
 * order of the GIFs as a select entity and the firmware as a Home
 * Assistant update entity. With a light sensor connected, the illuminance
 * is exposed as a sensor and the automatic brightness as a switch. The
 * source of the time is exposed as a diagnostic sensor, as well as the
 * battery state and the temperature of the real time clock if one is
 * connected. The temperature and humidity of the onboard sensor are exposed
 * as sensors, if the board has one.
 */
class Mqtt {
 private:
  WiFiClient _plain_client;
  WiFiClientSecure _secure_client;
  PubSubClient _mqtt_client;
  // PEM of the certificates, the TLS client only keeps pointers to them
  std::string _ca_pem;
  std::string _client_certificate_pem;
  std::string _client_key_pem;
  // Verification of the broker, /certs/mqtt/ca.crt pins the own CA of the
  // broker, otherwise the public CAs and the own CA of the device are
  // tried one after the other
  bool _pinned_ca = false;
  trust::Source _trust_sources[2] = {trust::Source::PUBLIC, trust::Source::OWN};
  uint8_t _trust_count = 1;
  uint8_t _trust_index = 0;
  bool _client_certificate = false;
  // TLS is enabled but the certificates are unusable, no connection is
  // made instead of falling back to an unencrypted one
  bool _tls_error = false;
  Handlers _handlers;
  uint32_t _last_reconnect_attempt = 0;
  uint32_t _reconnect_interval = RECONNECT_INTERVAL_MS;
  // Copy of the server, PubSubClient only keeps a pointer to it
  std::string _server;

  std::string _client_id;
  std::string _node_id;
  // Name of the device in Home Assistant, the hostname of the device
  std::string _device_name;
  std::string _availability_topic;
  std::string _light_state_topic;
  std::string _light_command_topic;
  std::string _update_state_topic;
  std::string _update_command_topic;
  std::string _gif_order_state_topic;
  std::string _gif_order_command_topic;
  std::string _illuminance_state_topic;
  std::string _illuminance_availability_topic;
  std::string _auto_brightness_state_topic;
  std::string _auto_brightness_command_topic;
  std::string _time_source_state_topic;
  std::string _rtc_temperature_state_topic;
  std::string _rtc_availability_topic;
  std::string _rtc_battery_state_topic;
  std::string _temperature_state_topic;
  std::string _humidity_state_topic;
  std::string _climate_availability_topic;
  std::string _sleep_enable_state_topic;
  std::string _sleep_enable_command_topic;
  std::string _sleep_start_state_topic;
  std::string _sleep_start_command_topic;
  std::string _sleep_end_state_topic;
  std::string _sleep_end_command_topic;
  std::string _show_time_state_topic;
  std::string _show_time_command_topic;
  std::string _show_date_state_topic;
  std::string _show_date_command_topic;
  // Last published illuminance, negative if published as unavailable
  float _published_lux = -1;
  uint32_t _published_lux_at = 0;
  bool _published_lux_once = false;
  // Last published temperature and humidity, NAN if published as
  // unavailable
  Climate _published_climate = {NAN, NAN};
  uint32_t _published_climate_at = 0;
  bool _published_climate_once = false;

  bool connect();
  bool setupTls();
  void applyTrust();
  void addDevice(JsonDocument& doc);
  void publishDiscovery();
  void publishLightSensorDiscovery(const std::string& prefix);
  void publishClockDiscovery(const std::string& prefix);
  void publishClimateDiscovery(const std::string& prefix);
  void publishSleepDiscovery(const std::string& prefix);
  void publishShowTimeDiscovery(const std::string& prefix);
  void onMessage(char* topic, uint8_t* payload, size_t length);
  void onLightCommand(uint8_t* payload, size_t length);

 public:
  explicit Mqtt(Handlers handlers);
  // The hostname tells multiple devices apart, e.g. esPINDMD-a1b2c3
  void begin(const std::string& hostname);
  void loop();
  void publishLightState();
  void publishUpdateState();
  void publishGifOrderState();
  void publishIlluminance(bool force = false);
  void publishAutoBrightnessState();
  void publishTimeSource();
  void publishRtcTemperature();
  void publishRtcBattery();
  void publishClimate(bool force = false);
  void publishSleepState();
  void publishShowTimeState();
  // Marks the device as unavailable and disconnects, e.g. before a deep
  // sleep, instead of waiting for the broker to notice the missing device
  void goOffline();
  bool connected();
  // Whether the broker is verified using ca.crt instead of the public CAs
  // How the broker is verified, e.g. "public CAs + own CA"
  const char* trustDescription() const;
  bool clientCertificate() const;
  // TLS is enabled but the certificates could not be used
  bool tlsError() const;
};

}  // namespace network::mqtt
