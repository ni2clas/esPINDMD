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

#include "Mqtt.hpp"

#include <esp_mac.h>
#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>

#include <algorithm>
#include <cmath>

#include "application/Clock.hpp"
#include "application/Sleep.hpp"
#include "controller/MemoryTrace.hpp"
#include "controller/Problems.hpp"
#include "network/TrustStore.hpp"
#include "storage/DeviceKey.hpp"
#include "storage/Sd.hpp"
#include "update/Version.hpp"

namespace network::mqtt {

namespace {

/**
 * Function used to check that the private key belongs to the certificate
 */
bool validKeyPair(const std::string& certificate_pem,
                  const std::string& key_pem) {
  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  mbedtls_pk_context key;
  mbedtls_pk_init(&key);
  bool ok =
      mbedtls_x509_crt_parse(
          &crt, reinterpret_cast<const unsigned char*>(certificate_pem.c_str()),
          certificate_pem.length() + 1) == 0 &&
      mbedtls_pk_parse_key(
          &key, reinterpret_cast<const unsigned char*>(key_pem.c_str()),
          key_pem.length() + 1, nullptr, 0) == 0 &&
      mbedtls_pk_check_pair(&crt.pk, &key) == 0;
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&crt);
  return ok;
}

/**
 * Function used to read a certificate file from the SD card
 *
 * @return false if the file exists but can't be used
 */
bool readCertificateFile(const char* path, std::string& pem, bool& found,
                         size_t max_size = MAX_CERTIFICATE_FILE_SIZE) {
  found = storage::sd::Sd::available() && storage::sd::Sd::exists(path);
  if (!found) return true;
  if (!storage::sd::Sd::readFile(path, pem, max_size)) {
    controller::problems::report(
        PROBLEM, "Failed to read %s, at most %u bytes are supported", path,
        static_cast<unsigned>(max_size));
    return false;
  }
  return true;
}

void wipe(std::string& text) {
  std::fill(text.begin(), text.end(), '\0');
  text.clear();
}

/**
 * Function used to replace the unencrypted client key on the SD card with
 * one encrypted using the device key. The unencrypted key is only removed
 * after reading back and decrypting the encrypted one succeeded.
 */
void sealClientKey(const std::string& key_pem) {
  using storage::device_key::DeviceKey;
  using storage::device_key::UnsealResult;
  using storage::sd::Sd;
  std::string sealed;
  if (!DeviceKey::seal(key_pem, sealed) ||
      !Sd::writeFile(CLIENT_SEALED_KEY_PATH, sealed)) {
    Serial.printf("MQTT: Failed to encrypt %s, it stays unencrypted\r\n",
                  CLIENT_KEY_PATH);
    return;
  }
  std::string written;
  std::string check;
  bool verified =
      Sd::readFile(CLIENT_SEALED_KEY_PATH, written, sealed.length()) &&
      DeviceKey::unseal(written, check) == UnsealResult::SUCCESS &&
      check == key_pem;
  wipe(check);
  if (!verified) {
    Serial.printf("MQTT: Failed to verify %s, %s stays unencrypted\r\n",
                  CLIENT_SEALED_KEY_PATH, CLIENT_KEY_PATH);
    return;
  }
  if (!Sd::wipeFile(CLIENT_KEY_PATH)) {
    Serial.printf("MQTT: Failed to remove the unencrypted %s\r\n",
                  CLIENT_KEY_PATH);
    return;
  }
  Serial.printf("MQTT: Encrypted %s to %s and removed the unencrypted key\r\n",
                CLIENT_KEY_PATH, CLIENT_SEALED_KEY_PATH);
}

/**
 * Function used to decrypt the client key encrypted on an earlier boot
 */
bool unsealClientKey(const std::string& sealed, std::string& key_pem) {
  using storage::device_key::DeviceKey;
  using storage::device_key::UnsealResult;
  switch (DeviceKey::unseal(sealed, key_pem)) {
    case UnsealResult::SUCCESS:
      return true;
    case UnsealResult::INVALID_FORMAT:
      controller::problems::report(PROBLEM, "%s is no encrypted key file",
                                   CLIENT_SEALED_KEY_PATH);
      return false;
    default:
      // Without the device key, e.g. after erasing the flash, or for a key
      // encrypted by another device
      controller::problems::report(
          PROBLEM,
          "%s can't be decrypted by this device or was changed, place the "
          "unencrypted key as %s again",
          CLIENT_SEALED_KEY_PATH, CLIENT_KEY_PATH);
      return false;
  }
}

/**
 * Function used to describe a state of PubSubClient, e.g. why connecting
 * failed
 */
const char* stateDescription(int state) {
  switch (state) {
    case MQTT_CONNECTION_TIMEOUT:
      return "no answer from the broker";
    case MQTT_CONNECTION_LOST:
      return "connection lost";
    case MQTT_CONNECT_FAILED:
      return "the broker can't be reached, check the server and the port";
    case MQTT_DISCONNECTED:
      return "disconnected";
    case MQTT_CONNECT_BAD_PROTOCOL:
      return "the broker doesn't support MQTT 3.1.1";
    case MQTT_CONNECT_BAD_CLIENT_ID:
      return "the broker rejected the client id";
    case MQTT_CONNECT_UNAVAILABLE:
      return "the broker is unavailable";
    case MQTT_CONNECT_BAD_CREDENTIALS:
      return "wrong username or password";
    case MQTT_CONNECT_UNAUTHORIZED:
      return "not authorized, check the username and password";
    default:
      return "unknown error";
  }
}

}  // namespace

bool consumePassword() {
  bool changed = password != stored_password;
  stored_password = password;
  wipe(password);
  if (changed) {
    Serial.println(stored_password.empty() ? "MQTT: Removed the password"
                                           : "MQTT: Stored the new password");
  }
  return changed;
}

std::string nodeId() {
  // Read from the eFuses like the hostname, so it doesn't depend on the
  // Wi-Fi interface being up. Home Assistant only allows [a-zA-Z0-9_-] in
  // node ids.
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char node_id[24];
  snprintf(node_id, sizeof(node_id), "espindmd_%02x%02x%02x%02x%02x%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return node_id;
}

/**
 * Constructor of the Mqtt class
 *
 * @param handlers Functions used to apply commands and retrieve states
 */
Mqtt::Mqtt(Handlers handlers)
    : _mqtt_client(_plain_client), _handlers(std::move(handlers)) {}

/**
 * Function used to set up the client and topics
 *
 * @param hostname Name of the device in Home Assistant, e.g. esPINDMD-a1b2c3
 */
void Mqtt::begin(const std::string& hostname) {
  _node_id = nodeId();
  _client_id = client_id.empty() ? _node_id : client_id;
  _device_name = hostname;
  Serial.printf("MQTT: Client id %s, node id %s\r\n", _client_id.c_str(),
                _node_id.c_str());

  std::string base = "espindmd/" + _node_id;
  _availability_topic = base + "/availability";
  _light_state_topic = base + "/matrix/state";
  _light_command_topic = base + "/matrix/set";
  _update_state_topic = base + "/update/state";
  _update_command_topic = base + "/update/install";
  _gif_order_state_topic = base + "/gif/order/state";
  _gif_order_command_topic = base + "/gif/order/set";
  _illuminance_state_topic = base + "/light_sensor/illuminance";
  _illuminance_availability_topic = base + "/light_sensor/availability";
  _auto_brightness_state_topic = base + "/matrix/auto_brightness/state";
  _auto_brightness_command_topic = base + "/matrix/auto_brightness/set";
  _time_source_state_topic = base + "/clock/source";
  _rtc_temperature_state_topic = base + "/rtc/temperature";
  _rtc_availability_topic = base + "/rtc/availability";
  _rtc_battery_state_topic = base + "/rtc/battery_low";
  _temperature_state_topic = base + "/climate/temperature";
  _humidity_state_topic = base + "/climate/humidity";
  _climate_availability_topic = base + "/climate/availability";
  _sleep_enable_state_topic = base + "/sleep/enable/state";
  _sleep_enable_command_topic = base + "/sleep/enable/set";
  _sleep_start_state_topic = base + "/sleep/start/state";
  _sleep_start_command_topic = base + "/sleep/start/set";
  _sleep_end_state_topic = base + "/sleep/end/state";
  _sleep_end_command_topic = base + "/sleep/end/set";
  _show_time_state_topic = base + "/show/time/state";
  _show_time_command_topic = base + "/show/time/set";
  _show_date_state_topic = base + "/show/date/state";
  _show_date_command_topic = base + "/show/date/set";

  if (tls) {
    _tls_error = !setupTls();
    if (_tls_error) {
      // The certificate that can't be used was reported already
      Serial.println(
          "MQTT: Not connecting, as TLS is enabled but the certificates in "
          "/certs/mqtt can't be used");
    } else {
      _mqtt_client.setClient(_secure_client);
    }
    if (port == DEFAULT_PORT) {
      Serial.printf(
          "MQTT: TLS is enabled on port %u, brokers usually use "
          "port %u for TLS\r\n",
          DEFAULT_PORT, DEFAULT_TLS_PORT);
    }
  } else {
    Serial.println("MQTT: TLS is disabled, the connection is unencrypted");
  }

  _server = server;
  _mqtt_client.setServer(_server.c_str(), port);
  _mqtt_client.setBufferSize(BUFFER_SIZE);
  _mqtt_client.setCallback(
      [this](char* topic, uint8_t* payload, size_t length) {
        onMessage(topic, payload, length);
      });

  connect();
}

/**
 * Function used to connect to the broker. On success the discovery,
 * availability and current states are published and the command topics
 * are subscribed.
 */
bool Mqtt::connect() {
  if (_tls_error || WiFi.status() != WL_CONNECTED) return false;

  Serial.printf("MQTT: Connecting to %s:%u%s...\r\n", _server.c_str(), port,
                tls ? " using TLS" : "");
  const char* user = username.empty() ? nullptr : username.c_str();
  const char* pass =
      stored_password.empty() ? nullptr : stored_password.c_str();
  // The last will marks the device as unavailable if the connection drops
  if (!_mqtt_client.connect(_client_id.c_str(), user, pass,
                            _availability_topic.c_str(), 0, true, "offline")) {
    int state = _mqtt_client.state();
    char error[128] = "";
    if (tls && _secure_client.lastError(error, sizeof(error)) == 0) {
      error[0] = '\0';
    }
    controller::problems::report(PROBLEM, "Connecting to %s:%u failed: %s%s%s",
                                 _server.c_str(), port, stateDescription(state),
                                 error[0] ? ", TLS: " : "", error);
    if (tls) {
      // Trusting the public CAs and the own CA, the other one is tried on
      // the next attempt
      if (_trust_count > 1 &&
          trust::TrustStore::verificationFailed(_secure_client)) {
        trust::Source failed = _trust_sources[_trust_index];
        _trust_index = (_trust_index + 1) % _trust_count;
        applyTrust();
        Serial.printf(
            "MQTT: The broker is not trusted by the %s, trying the "
            "%s next\r\n",
            trust::TrustStore::name(failed),
            trust::TrustStore::name(_trust_sources[_trust_index]));
      }
    }
    return false;
  }
  Serial.println("MQTT: Connected to server!");
  controller::problems::clear(PROBLEM);
  controller::memory::trace("MQTT connected");

  publishDiscovery();
  _mqtt_client.publish(_availability_topic.c_str(), "online", true);
  _mqtt_client.subscribe(_light_command_topic.c_str());
  _mqtt_client.subscribe(_update_command_topic.c_str());
  _mqtt_client.subscribe(_gif_order_command_topic.c_str());
  if (_handlers.get_illuminance) {
    _mqtt_client.subscribe(_auto_brightness_command_topic.c_str());
  }
  if (_handlers.get_sleep) {
    _mqtt_client.subscribe(_sleep_enable_command_topic.c_str());
    _mqtt_client.subscribe(_sleep_start_command_topic.c_str());
    _mqtt_client.subscribe(_sleep_end_command_topic.c_str());
  }
  if (_handlers.get_show_times) {
    _mqtt_client.subscribe(_show_time_command_topic.c_str());
    _mqtt_client.subscribe(_show_date_command_topic.c_str());
  }
  publishLightState();
  publishUpdateState();
  publishGifOrderState();
  publishIlluminance(true);
  publishAutoBrightnessState();
  publishTimeSource();
  publishRtcTemperature();
  publishRtcBattery();
  publishClimate(true);
  publishSleepState();
  publishShowTimeState();
  return true;
}

/**
 * Function used to keep the connection alive and process incoming
 * messages, reconnects in a non-blocking manner if the connection is lost.
 * Needs to be called frequently.
 */
void Mqtt::loop() {
  if (_mqtt_client.connected()) {
    _mqtt_client.loop();
    return;
  }
  // Without Wi-Fi there is nothing to back off from
  if (WiFi.status() != WL_CONNECTED) return;
  uint32_t now = millis();
  if (now - _last_reconnect_attempt < _reconnect_interval) return;
  _last_reconnect_attempt = now;
  if (connect()) {
    _reconnect_interval = RECONNECT_INTERVAL_MS;
  } else {
    _reconnect_interval =
        std::min(_reconnect_interval * 2, MAX_RECONNECT_INTERVAL_MS);
  }
}

/**
 * Function used to add the device information shared by all entities
 */
void Mqtt::addDevice(JsonDocument& doc) {
  JsonObject device = doc["device"].to<JsonObject>();
  device["identifiers"].add(_node_id);
  device["name"] = _device_name;
  device["model"] = "esPINDMD";
  device["model_id"] = ESPINDMD_ENV;
  device["sw_version"] = ESPINDMD_VERSION;
}

/**
 * Function used to publish the Home Assistant discovery of all entities
 * see https://www.home-assistant.io/integrations/light.mqtt/#json-schema
 * https://www.home-assistant.io/integrations/update.mqtt/
 * https://www.home-assistant.io/integrations/select.mqtt/
 * https://www.home-assistant.io/integrations/sensor.mqtt/
 * and https://www.home-assistant.io/integrations/switch.mqtt/
 */
void Mqtt::publishDiscovery() {
  std::string payload;
  std::string prefix = std::string(DISCOVERY_PREFIX);

  // Matrix as light with on/off, brightness and the text colour
  JsonDocument light;
  addDevice(light);
  light["name"] = "Matrix";
  light["unique_id"] = _node_id + "_matrix";
  light["schema"] = "json";
  light["availability_topic"] = _availability_topic;
  light["command_topic"] = _light_command_topic;
  light["state_topic"] = _light_state_topic;
  light["supported_color_modes"].add("rgb");
  serializeJson(light, payload);
  // Retained, so Home Assistant picks up the device after a restart
  if (!_mqtt_client.publish(
          (prefix + "/light/" + _node_id + "/matrix/config").c_str(),
          payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish light discovery!");
  }

  // Firmware as update entity
  JsonDocument update;
  addDevice(update);
  update["name"] = "Firmware";
  update["unique_id"] = _node_id + "_firmware";
  update["device_class"] = "firmware";
  update["entity_category"] = "config";
  update["availability_topic"] = _availability_topic;
  update["state_topic"] = _update_state_topic;
  update["command_topic"] = _update_command_topic;
  update["payload_install"] = PAYLOAD_INSTALL;
  payload.clear();
  serializeJson(update, payload);
  if (!_mqtt_client.publish(
          (prefix + "/update/" + _node_id + "/firmware/config").c_str(),
          payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish update discovery!");
  }

  // Order of the GIFs as select
  JsonDocument gif_order;
  addDevice(gif_order);
  gif_order["name"] = "GIF order";
  gif_order["unique_id"] = _node_id + "_gif_order";
  gif_order["entity_category"] = "config";
  gif_order["icon"] = "mdi:shuffle-variant";
  gif_order["availability_topic"] = _availability_topic;
  gif_order["state_topic"] = _gif_order_state_topic;
  gif_order["command_topic"] = _gif_order_command_topic;
  gif_order["options"].add(GIF_ORDER_RANDOM);
  gif_order["options"].add(GIF_ORDER_SEQUENTIAL);
  payload.clear();
  serializeJson(gif_order, payload);
  if (!_mqtt_client.publish(
          (prefix + "/select/" + _node_id + "/gif_order/config").c_str(),
          payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish GIF order discovery!");
  }

  publishLightSensorDiscovery(prefix);
  publishClockDiscovery(prefix);
  publishClimateDiscovery(prefix);
  publishSleepDiscovery(prefix);
  publishShowTimeDiscovery(prefix);
}

/**
 * Function used to publish the discovery of the show times of the time and
 * the date as number entities, see
 * https://www.home-assistant.io/integrations/number.mqtt/
 */
void Mqtt::publishShowTimeDiscovery(const std::string& prefix) {
  if (!_handlers.get_show_times) return;
  struct ShowEntity {
    const char* key;
    const char* name;
    const char* icon;
    const std::string& state_topic;
    const std::string& command_topic;
  };
  const ShowEntity entities[] = {
      {"show_time", "Time duration", "mdi:clock-outline",
       _show_time_state_topic, _show_time_command_topic},
      {"show_date", "Date duration", "mdi:calendar", _show_date_state_topic,
       _show_date_command_topic},
  };
  for (const ShowEntity& entity : entities) {
    JsonDocument number;
    addDevice(number);
    number["name"] = entity.name;
    number["unique_id"] = _node_id + "_" + entity.key;
    number["entity_category"] = "config";
    number["icon"] = entity.icon;
    number["device_class"] = "duration";
    number["unit_of_measurement"] = "s";
    number["mode"] = "box";
    number["min"] = application::clock::SHOW_MIN_S;
    number["max"] = application::clock::SHOW_MAX_S;
    number["step"] = 1;
    number["availability_topic"] = _availability_topic;
    number["state_topic"] = entity.state_topic;
    number["command_topic"] = entity.command_topic;
    std::string payload;
    serializeJson(number, payload);
    if (!_mqtt_client.publish(
            (prefix + "/number/" + _node_id + "/" + entity.key + "/config")
                .c_str(),
            payload.c_str(), true)) {
      Serial.printf("MQTT: Failed to publish %s discovery!\r\n", entity.name);
    }
  }
}

/**
 * Function used to publish the discovery of the sleep schedule, a switch
 * and the start and end time as text entities validated by Home Assistant
 */
void Mqtt::publishSleepDiscovery(const std::string& prefix) {
  if (!_handlers.get_sleep) return;
  std::string payload;
  JsonDocument schedule;
  addDevice(schedule);
  schedule["name"] = "Sleep schedule";
  schedule["unique_id"] = _node_id + "_sleep_enable";
  schedule["entity_category"] = "config";
  schedule["icon"] = "mdi:sleep";
  schedule["availability_topic"] = _availability_topic;
  schedule["state_topic"] = _sleep_enable_state_topic;
  schedule["command_topic"] = _sleep_enable_command_topic;
  serializeJson(schedule, payload);
  if (!_mqtt_client.publish(
          (prefix + "/switch/" + _node_id + "/sleep_enable/config").c_str(),
          payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish sleep schedule discovery!");
  }

  struct TimeEntity {
    const char* key;
    const char* name;
    const char* icon;
    const std::string& state_topic;
    const std::string& command_topic;
  };
  const TimeEntity entities[] = {
      {"sleep_start", "Sleep start", "mdi:clock-start",
       _sleep_start_state_topic, _sleep_start_command_topic},
      {"sleep_end", "Sleep end", "mdi:clock-end", _sleep_end_state_topic,
       _sleep_end_command_topic},
  };
  for (const TimeEntity& entity : entities) {
    JsonDocument text;
    addDevice(text);
    text["name"] = entity.name;
    text["unique_id"] = _node_id + "_" + entity.key;
    text["entity_category"] = "config";
    text["icon"] = entity.icon;
    text["availability_topic"] = _availability_topic;
    text["state_topic"] = entity.state_topic;
    text["command_topic"] = entity.command_topic;
    text["min"] = application::sleep::TIME_LENGTH;
    text["max"] = application::sleep::TIME_LENGTH;
    text["pattern"] = application::sleep::TIME_PATTERN;
    payload.clear();
    serializeJson(text, payload);
    if (!_mqtt_client.publish(
            (prefix + "/text/" + _node_id + "/" + entity.key + "/config")
                .c_str(),
            payload.c_str(), true)) {
      Serial.printf("MQTT: Failed to publish %s discovery!\r\n", entity.name);
    }
  }
}

/**
 * Function used to publish the discovery of the light sensor entities. As
 * the sensor is optional, the entities are removed if it is not connected,
 * otherwise they would stay in Home Assistant after removing the sensor.
 */
void Mqtt::publishLightSensorDiscovery(const std::string& prefix) {
  std::string illuminance_topic =
      prefix + "/sensor/" + _node_id + "/illuminance/config";
  std::string auto_brightness_topic =
      prefix + "/switch/" + _node_id + "/auto_brightness/config";
  if (!_handlers.get_illuminance) {
    // An empty retained payload removes the entity
    _mqtt_client.publish(illuminance_topic.c_str(), "", true);
    _mqtt_client.publish(auto_brightness_topic.c_str(), "", true);
    return;
  }

  // Illuminance as sensor, unavailable while the sensor is not responding
  JsonDocument illuminance;
  addDevice(illuminance);
  illuminance["name"] = "Illuminance";
  illuminance["unique_id"] = _node_id + "_illuminance";
  illuminance["device_class"] = "illuminance";
  illuminance["state_class"] = "measurement";
  illuminance["unit_of_measurement"] = "lx";
  illuminance["suggested_display_precision"] = 0;
  illuminance["availability_mode"] = "all";
  illuminance["availability"][0]["topic"] = _availability_topic;
  illuminance["availability"][1]["topic"] = _illuminance_availability_topic;
  illuminance["state_topic"] = _illuminance_state_topic;
  std::string payload;
  serializeJson(illuminance, payload);
  if (!_mqtt_client.publish(illuminance_topic.c_str(), payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish illuminance discovery!");
  }

  // Automatic brightness as switch
  JsonDocument auto_brightness;
  addDevice(auto_brightness);
  auto_brightness["name"] = "Auto brightness";
  auto_brightness["unique_id"] = _node_id + "_auto_brightness";
  auto_brightness["entity_category"] = "config";
  auto_brightness["icon"] = "mdi:brightness-auto";
  auto_brightness["availability_topic"] = _availability_topic;
  auto_brightness["state_topic"] = _auto_brightness_state_topic;
  auto_brightness["command_topic"] = _auto_brightness_command_topic;
  payload.clear();
  serializeJson(auto_brightness, payload);
  if (!_mqtt_client.publish(auto_brightness_topic.c_str(), payload.c_str(),
                            true)) {
    Serial.println("MQTT: Failed to publish auto brightness discovery!");
  }
}

/**
 * Function used to publish the discovery of the clock entities, the
 * entities of the RTC are removed if no RTC is connected
 */
void Mqtt::publishClockDiscovery(const std::string& prefix) {
  // Source of the time as enum sensor
  JsonDocument time_source;
  addDevice(time_source);
  time_source["name"] = "Time source";
  time_source["unique_id"] = _node_id + "_time_source";
  time_source["device_class"] = "enum";
  time_source["entity_category"] = "diagnostic";
  time_source["icon"] = "mdi:clock-check-outline";
  for (const char* option : TIME_SOURCES) time_source["options"].add(option);
  time_source["availability_topic"] = _availability_topic;
  time_source["state_topic"] = _time_source_state_topic;
  std::string payload;
  serializeJson(time_source, payload);
  if (!_mqtt_client.publish(
          (prefix + "/sensor/" + _node_id + "/time_source/config").c_str(),
          payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish time source discovery!");
  }

  // Battery of the RTC, low if the RTC lost its time at power on
  std::string battery_topic =
      prefix + "/binary_sensor/" + _node_id + "/rtc_battery/config";
  if (_handlers.get_rtc_battery_low) {
    JsonDocument battery;
    addDevice(battery);
    battery["name"] = "RTC battery";
    battery["unique_id"] = _node_id + "_rtc_battery";
    battery["device_class"] = "battery";
    battery["entity_category"] = "diagnostic";
    battery["availability_topic"] = _availability_topic;
    battery["state_topic"] = _rtc_battery_state_topic;
    payload.clear();
    serializeJson(battery, payload);
    if (!_mqtt_client.publish(battery_topic.c_str(), payload.c_str(), true)) {
      Serial.println("MQTT: Failed to publish RTC battery discovery!");
    }
  } else {
    // An empty retained payload removes the entity
    _mqtt_client.publish(battery_topic.c_str(), "", true);
  }

  std::string temperature_topic =
      prefix + "/sensor/" + _node_id + "/rtc_temperature/config";
  if (!_handlers.get_rtc_temperature) {
    // An empty retained payload removes the entity
    _mqtt_client.publish(temperature_topic.c_str(), "", true);
    return;
  }

  // Temperature of the RTC, unavailable while it is not responding
  JsonDocument temperature;
  addDevice(temperature);
  temperature["name"] = "RTC temperature";
  temperature["unique_id"] = _node_id + "_rtc_temperature";
  temperature["device_class"] = "temperature";
  temperature["state_class"] = "measurement";
  temperature["unit_of_measurement"] = "\u00b0C";
  temperature["suggested_display_precision"] = 1;
  temperature["entity_category"] = "diagnostic";
  temperature["availability_mode"] = "all";
  temperature["availability"][0]["topic"] = _availability_topic;
  temperature["availability"][1]["topic"] = _rtc_availability_topic;
  temperature["state_topic"] = _rtc_temperature_state_topic;
  payload.clear();
  serializeJson(temperature, payload);
  if (!_mqtt_client.publish(temperature_topic.c_str(), payload.c_str(), true)) {
    Serial.println("MQTT: Failed to publish RTC temperature discovery!");
  }
}

/**
 * Function used to publish the discovery of the temperature and humidity
 * sensors, they are removed if the board has no such sensor
 */
void Mqtt::publishClimateDiscovery(const std::string& prefix) {
  struct ClimateEntity {
    const char* id;
    const char* name;
    const char* device_class;
    const char* unit;
    const std::string& state_topic;
  };
  const ClimateEntity entities[] = {
      {"temperature", "Temperature", "temperature", "\u00b0C",
       _temperature_state_topic},
      {"humidity", "Humidity", "humidity", "%", _humidity_state_topic},
  };
  for (const ClimateEntity& entity : entities) {
    std::string topic =
        prefix + "/sensor/" + _node_id + "/" + entity.id + "/config";
    if (!_handlers.get_climate) {
      // An empty retained payload removes the entity
      _mqtt_client.publish(topic.c_str(), "", true);
      continue;
    }
    JsonDocument doc;
    addDevice(doc);
    doc["name"] = entity.name;
    doc["unique_id"] = _node_id + "_" + entity.id;
    doc["device_class"] = entity.device_class;
    doc["state_class"] = "measurement";
    doc["unit_of_measurement"] = entity.unit;
    doc["suggested_display_precision"] = 1;
    doc["availability_mode"] = "all";
    doc["availability"][0]["topic"] = _availability_topic;
    doc["availability"][1]["topic"] = _climate_availability_topic;
    doc["state_topic"] = entity.state_topic;
    std::string payload;
    serializeJson(doc, payload);
    if (!_mqtt_client.publish(topic.c_str(), payload.c_str(), true)) {
      Serial.printf("MQTT: Failed to publish %s discovery!\r\n", entity.id);
    }
  }
}

/**
 * Function used to publish the current state of the matrix
 */
void Mqtt::publishLightState() {
  if (!_mqtt_client.connected()) return;

  LightState state = _handlers.get_light_state();
  JsonDocument doc;
  doc["state"] = state.on ? "ON" : "OFF";
  doc["brightness"] = state.brightness;
  doc["color_mode"] = "rgb";
  JsonObject colour = doc["color"].to<JsonObject>();
  colour["r"] = state.colour.r;
  colour["g"] = state.colour.g;
  colour["b"] = state.colour.b;

  std::string payload;
  serializeJson(doc, payload);
  _mqtt_client.publish(_light_state_topic.c_str(), payload.c_str(), true);
}

/**
 * Function used to publish the current state of the firmware update
 */
void Mqtt::publishUpdateState() {
  if (!_mqtt_client.connected()) return;

  UpdateState state = _handlers.get_update_state();
  JsonDocument doc;
  doc["installed_version"] = state.installed_version;
  doc["latest_version"] = state.latest_version;
  if (!state.release_url.empty()) doc["release_url"] = state.release_url;
  if (!state.release_summary.empty()) {
    doc["release_summary"] = state.release_summary;
  }
  doc["in_progress"] = state.in_progress;
  if (state.percentage >= 0) {
    doc["update_percentage"] = state.percentage;
  } else {
    doc["update_percentage"] = nullptr;
  }

  std::string payload;
  serializeJson(doc, payload);
  _mqtt_client.publish(_update_state_topic.c_str(), payload.c_str(), true);
}

/**
 * Function used to publish the current order of the GIFs
 */
void Mqtt::goOffline() {
  if (!_mqtt_client.connected()) return;
  _mqtt_client.publish(_availability_topic.c_str(), "offline", true);
  _mqtt_client.disconnect();
}

void Mqtt::publishSleepState() {
  if (!_mqtt_client.connected() || !_handlers.get_sleep) return;
  SleepState state = _handlers.get_sleep();
  _mqtt_client.publish(_sleep_enable_state_topic.c_str(),
                       state.enable ? "ON" : "OFF", true);
  _mqtt_client.publish(_sleep_start_state_topic.c_str(), state.start.c_str(),
                       true);
  _mqtt_client.publish(_sleep_end_state_topic.c_str(), state.end.c_str(), true);
}

void Mqtt::publishShowTimeState() {
  if (!_mqtt_client.connected() || !_handlers.get_show_times) return;
  ShowTimes times = _handlers.get_show_times();
  _mqtt_client.publish(_show_time_state_topic.c_str(),
                       std::to_string(times.time_s).c_str(), true);
  _mqtt_client.publish(_show_date_state_topic.c_str(),
                       std::to_string(times.date_s).c_str(), true);
}

void Mqtt::publishGifOrderState() {
  if (!_mqtt_client.connected()) return;
  const char* state =
      _handlers.get_gif_random() ? GIF_ORDER_RANDOM : GIF_ORDER_SEQUENTIAL;
  _mqtt_client.publish(_gif_order_state_topic.c_str(), state, true);
}

/**
 * Function used to publish the illuminance of the light sensor. Changes are
 * throttled, as the sensor is read every second.
 *
 * @param force Publish even if the illuminance barely changed
 */
void Mqtt::publishIlluminance(bool force) {
  if (!_mqtt_client.connected() || !_handlers.get_illuminance) return;

  float lux = _handlers.get_illuminance();
  bool available = lux >= 0;
  bool was_available = _published_lux >= 0;
  uint32_t elapsed = millis() - _published_lux_at;
  if (!force && _published_lux_once && available == was_available) {
    if (!available) return;
    float threshold = std::max(1.0f, _published_lux * ILLUMINANCE_CHANGE);
    bool changed = std::fabs(lux - _published_lux) >= threshold;
    if (elapsed < ILLUMINANCE_MIN_INTERVAL_MS) return;
    if (!changed && elapsed < ILLUMINANCE_MAX_INTERVAL_MS) return;
  }

  if (available) {
    char value[16];
    snprintf(value, sizeof(value), "%.1f", lux);
    _mqtt_client.publish(_illuminance_state_topic.c_str(), value, true);
  }
  _mqtt_client.publish(_illuminance_availability_topic.c_str(),
                       available ? "online" : "offline", true);
  _published_lux = available ? lux : -1;
  _published_lux_at = millis();
  _published_lux_once = true;
}

/**
 * Function used to publish whether the automatic brightness is enabled
 */
void Mqtt::publishAutoBrightnessState() {
  if (!_mqtt_client.connected() || !_handlers.get_auto_brightness) return;
  _mqtt_client.publish(_auto_brightness_state_topic.c_str(),
                       _handlers.get_auto_brightness() ? "ON" : "OFF", true);
}

/**
 * Function used to publish the source of the current time
 */
void Mqtt::publishTimeSource() {
  if (!_mqtt_client.connected() || !_handlers.get_time_source) return;
  _mqtt_client.publish(_time_source_state_topic.c_str(),
                       _handlers.get_time_source(), true);
}

/**
 * Function used to publish the temperature of the RTC, it only changes
 * about once a minute, so no throttling is needed
 */
void Mqtt::publishRtcTemperature() {
  if (!_mqtt_client.connected() || !_handlers.get_rtc_temperature) return;
  float temperature = _handlers.get_rtc_temperature();
  bool available = !std::isnan(temperature);
  if (available) {
    char value[16];
    snprintf(value, sizeof(value), "%.2f", temperature);
    _mqtt_client.publish(_rtc_temperature_state_topic.c_str(), value, true);
  }
  _mqtt_client.publish(_rtc_availability_topic.c_str(),
                       available ? "online" : "offline", true);
}

/**
 * Function used to publish the temperature and humidity of the onboard
 * sensor. Small changes are only published every few minutes.
 *
 * @param force Publish even if the values barely changed
 */
void Mqtt::publishClimate(bool force) {
  if (!_mqtt_client.connected() || !_handlers.get_climate) return;
  Climate climate = _handlers.get_climate();
  bool available = !std::isnan(climate.temperature);
  bool was_available = !std::isnan(_published_climate.temperature);
  if (!force && _published_climate_once && available == was_available) {
    if (!available) return;
    bool changed =
        std::fabs(climate.temperature - _published_climate.temperature) >=
            TEMPERATURE_CHANGE ||
        std::fabs(climate.humidity - _published_climate.humidity) >=
            HUMIDITY_CHANGE;
    if (!changed &&
        millis() - _published_climate_at < CLIMATE_MAX_INTERVAL_MS) {
      return;
    }
  }
  if (available) {
    char value[16];
    snprintf(value, sizeof(value), "%.2f", climate.temperature);
    _mqtt_client.publish(_temperature_state_topic.c_str(), value, true);
    snprintf(value, sizeof(value), "%.1f", climate.humidity);
    _mqtt_client.publish(_humidity_state_topic.c_str(), value, true);
  }
  _mqtt_client.publish(_climate_availability_topic.c_str(),
                       available ? "online" : "offline", true);
  _published_climate = available ? climate : Climate{NAN, NAN};
  _published_climate_at = millis();
  _published_climate_once = true;
}

/**
 * Function used to publish the battery state of the RTC, ON if it is low.
 * It is only known from the power on, so it doesn't change afterwards.
 */
void Mqtt::publishRtcBattery() {
  if (!_mqtt_client.connected() || !_handlers.get_rtc_battery_low) return;
  _mqtt_client.publish(_rtc_battery_state_topic.c_str(),
                       _handlers.get_rtc_battery_low() ? "ON" : "OFF", true);
}

/**
 * Callback invoked whenever a message gets published to a subscribed topic
 */
void Mqtt::onMessage(char* topic, uint8_t* payload, size_t length) {
  if (_light_command_topic == topic) {
    onLightCommand(payload, length);
  } else if (_update_command_topic == topic) {
    if (length == strlen(PAYLOAD_INSTALL) &&
        memcmp(payload, PAYLOAD_INSTALL, length) == 0) {
      _handlers.on_install();
    }
  } else if (_gif_order_command_topic == topic) {
    std::string option(reinterpret_cast<char*>(payload), length);
    if (option == GIF_ORDER_RANDOM || option == GIF_ORDER_SEQUENTIAL) {
      _handlers.on_gif_order(option == GIF_ORDER_RANDOM);
    } else {
      Serial.printf("MQTT: Invalid GIF order: %s\r\n", option.c_str());
    }
    // Confirm the state, this also resets an invalid selection
    publishGifOrderState();
  } else if (_auto_brightness_command_topic == topic &&
             _handlers.on_auto_brightness) {
    std::string state(reinterpret_cast<char*>(payload), length);
    if (state == "ON" || state == "OFF") {
      _handlers.on_auto_brightness(state == "ON");
    }
    publishAutoBrightnessState();
  } else if (_sleep_enable_command_topic == topic &&
             _handlers.on_sleep_enable) {
    std::string state(reinterpret_cast<char*>(payload), length);
    if (state == "ON" || state == "OFF")
      _handlers.on_sleep_enable(state == "ON");
    publishSleepState();
  } else if ((_sleep_start_command_topic == topic ||
              _sleep_end_command_topic == topic) &&
             _handlers.on_sleep_time) {
    std::string time(reinterpret_cast<char*>(payload), length);
    if (!_handlers.on_sleep_time(_sleep_start_command_topic == topic, time)) {
      Serial.printf("MQTT: Invalid sleep time: %s\r\n", time.c_str());
    }
    // Confirm the state, this also resets an invalid input
    publishSleepState();
  } else if ((_show_time_command_topic == topic ||
              _show_date_command_topic == topic) &&
             _handlers.on_show_time) {
    // Home Assistant sends whole numbers as e.g. "30" or "30.0"
    std::string text(reinterpret_cast<char*>(payload), length);
    char* end = nullptr;
    float seconds = strtof(text.c_str(), &end);
    bool number = !text.empty() && *end == '\0' && std::isfinite(seconds) &&
                  seconds == std::floor(seconds);
    if (!number || !_handlers.on_show_time(_show_date_command_topic == topic,
                                           static_cast<int32_t>(seconds))) {
      Serial.printf("MQTT: Invalid show time: %s\r\n", text.c_str());
    }
    // Confirm the state, this also resets an invalid input
    publishShowTimeState();
  }
}

/**
 * Function used to handle light commands.
 * Expects payloads like
 * {"state": "ON", "brightness": 128, "color": {"r": 255, "g": 0, "b": 0}}
 */
void Mqtt::onLightCommand(uint8_t* payload, size_t length) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload, length);
  if (err) {
    Serial.printf("MQTT: Invalid command: %s\r\n", err.c_str());
    return;
  }

  LightCommand command;
  if (doc["state"].is<const char*>()) {
    command.on = strcmp(doc["state"].as<const char*>(), "ON") == 0;
  }
  if (doc["brightness"].is<uint8_t>()) {
    command.brightness = doc["brightness"].as<uint8_t>();
  }
  JsonObject colour = doc["color"];
  if (colour["r"].is<uint8_t>() && colour["g"].is<uint8_t>() &&
      colour["b"].is<uint8_t>()) {
    command.colour =
        Colour{colour["r"].as<uint8_t>(), colour["g"].as<uint8_t>(),
               colour["b"].as<uint8_t>()};
  }
  _handlers.on_light_command(command);
  // Confirm the new state, Home Assistant waits for it
  publishLightState();
}

/**
 * Function used to check if the client is connected to the broker
 */
bool Mqtt::connected() { return _mqtt_client.connected(); }

const char* Mqtt::trustDescription() const {
  if (_pinned_ca) return "own CA (mqtt)";
  return _trust_count > 1 ? "public CAs + own CA" : "public CAs";
}

/**
 * Function used to configure the TLS client for the current trust source
 */
void Mqtt::applyTrust() {
  trust::TrustStore::apply(_secure_client, _trust_sources[_trust_index],
                           _pinned_ca ? &_ca_pem : nullptr);
}

bool Mqtt::clientCertificate() const { return _client_certificate; }

bool Mqtt::tlsError() const { return _tls_error; }

/**
 * Function used to configure the TLS client using the certificates on the
 * SD card, see CERTIFICATE_DIRECTORY
 *
 * @return false if a certificate exists but can't be used
 */
bool Mqtt::setupTls() {
  bool found = false;
  if (!readCertificateFile(CA_CERTIFICATE_PATH, _ca_pem, found)) return false;
  if (found) {
    if (!trust::TrustStore::validCertificate(_ca_pem)) {
      controller::problems::report(PROBLEM, "%s is no valid PEM certificate",
                                   CA_CERTIFICATE_PATH);
      return false;
    }
    // Only this CA is trusted for MQTT
    _pinned_ca = true;
    _trust_sources[0] = trust::Source::OWN;
    _trust_count = 1;
    Serial.printf("MQTT: Verifying the broker using %s only\r\n",
                  CA_CERTIFICATE_PATH);
  } else {
    _trust_sources[0] = trust::Source::PUBLIC;
    _trust_sources[1] = trust::Source::OWN;
    _trust_count = trust::TrustStore::hasOwnCa() ? 2 : 1;
    Serial.printf(
        "MQTT: Verifying the broker using the %s\r\n",
        _trust_count > 1 ? "public CAs and the own CA" : "public CAs");
  }
  _trust_index = 0;
  applyTrust();

  bool certificate_found = false;
  bool key_found = false;
  bool sealed_key_found = false;
  std::string sealed_key;
  // An unencrypted key replaces the encrypted one, e.g. a renewed key
  if (!readCertificateFile(CLIENT_CERTIFICATE_PATH, _client_certificate_pem,
                           certificate_found) ||
      !readCertificateFile(CLIENT_KEY_PATH, _client_key_pem, key_found) ||
      (!key_found && !readCertificateFile(CLIENT_SEALED_KEY_PATH, sealed_key,
                                          sealed_key_found,
                                          MAX_CERTIFICATE_FILE_SIZE + 64))) {
    return false;
  }
  if (certificate_found != (key_found || sealed_key_found)) {
    controller::problems::report(PROBLEM, "%s and %s are only used together",
                                 CLIENT_CERTIFICATE_PATH, CLIENT_KEY_PATH);
    return false;
  }
  if (certificate_found) {
    if (sealed_key_found && !unsealClientKey(sealed_key, _client_key_pem)) {
      return false;
    }
    if (!validKeyPair(_client_certificate_pem, _client_key_pem)) {
      controller::problems::report(
          PROBLEM,
          "%s and the client key are invalid or don't belong together, "
          "password protected keys are not supported",
          CLIENT_CERTIFICATE_PATH);
      wipe(_client_key_pem);
      return false;
    }
    if (key_found) sealClientKey(_client_key_pem);
    _secure_client.setCertificate(_client_certificate_pem.c_str());
    _secure_client.setPrivateKey(_client_key_pem.c_str());
    _client_certificate = true;
    Serial.println("MQTT: Authenticating using the client certificate");
  }
  _secure_client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
  return true;
}

}  // namespace network::mqtt
