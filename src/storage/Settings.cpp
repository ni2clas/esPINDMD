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

#include "Settings.hpp"

#include <driver/gpio.h>
#include <esp_private/esp_gpio_reserve.h>

#include <cstring>
#include <type_traits>

#include "application/Clock.hpp"
#include "application/TimeFormat.hpp"
#include "application/Sleep.hpp"
#include "bus/I2c.hpp"
#include "display/Fonts.hpp"
#include "display/Matrix.hpp"
#include "network/Auth.hpp"
#include "network/Certificate.hpp"
#include "network/Mqtt.hpp"
#include "network/Wifi.hpp"
#include "rtc/Rtc.hpp"
#include "sensor/LightSensor.hpp"
#include "sensor/Shtc3.hpp"
#include "storage/Sd.hpp"
#include "update/Ota.hpp"

namespace storage::settings {

namespace clock = application::clock;
namespace sleep = application::sleep;
namespace i2c = bus::i2c;
namespace matrix = display::matrix;
namespace mqtt = network::mqtt;
namespace wifi = network::wifi;
namespace auth = network::auth;
namespace certificate = network::certificate;
namespace sd = storage::sd;
namespace light = sensor::light;
namespace ota = update::ota;

// GPIO range covering the ESP32 and the ESP32-S3, -1 marks unused pins
constexpr int32_t PIN_MIN = -1;
constexpr int32_t PIN_MAX = 48;

/**
 * Function used to get the GPIOs ESP-IDF reserved during its startup, e.g.
 * for the flash and the PSRAM. Drivers started later, e.g. the SPI bus of
 * the SD card, reserve their pins as well, so asking ESP-IDF later would
 * report the pins of the device's own components as taken.
 */
static uint64_t startupReservedPins() {
  uint64_t mask = 0;
  for (int pin = 0; pin <= PIN_MAX; pin++) {
    if (GPIO_IS_VALID_GPIO(pin) && esp_gpio_is_reserved(BIT64(pin))) {
      mask |= BIT64(pin);
    }
  }
  return mask;
}

// Taken during the static initialisation, before setup() starts any driver
static const uint64_t STARTUP_RESERVED_PINS = startupReservedPins();

/**
 * Function used to check if a GPIO is taken by the chip itself: the flash
 * and the PSRAM, also octal PSRAM, and the USB port used for the console
 * and for flashing
 */
static bool reservedPin(int32_t pin) {
#if CONFIG_IDF_TARGET_ESP32S3
  if (pin >= 26 && pin <= 32) return true;
#if CONFIG_SPIRAM_MODE_OCT || CONFIG_ESPTOOLPY_OCT_FLASH
  if (pin >= 33 && pin <= 37) return true;
#endif
  if (pin == 19 || pin == 20) return true;
#endif
  return STARTUP_RESERVED_PINS & BIT64(pin);
}

bool usablePin(int32_t pin, std::string& error) {
  if (pin < 0) return true;
  if (!GPIO_IS_VALID_GPIO(pin)) {
    error = "GPIO " + std::to_string(pin) + " doesn't exist on this chip";
    return false;
  }
  if (pin == i2c::INTERNAL_SDA || pin == i2c::INTERNAL_SCL) {
    error = "GPIO " + std::to_string(pin) + " is used by the onboard I2C bus";
    return false;
  }
  if (reservedPin(pin)) {
    error = "GPIO " + std::to_string(pin) +
            " is used by the flash, the PSRAM or the USB port";
    return false;
  }
  return true;
}

// Pins changed together, see setPendingPins()
static std::vector<std::pair<const Setting*, int32_t>> pending_pins;

/**
 * Function used to get the pin of a setting after the pending changes
 */
static int32_t pinAfterChanges(const Setting& setting) {
  for (const auto& [pending, pin] : pending_pins) {
    if (pending == &setting) return pin;
  }
  return setting.number();
}

/**
 * Function used to check that a pin can be used and isn't used by another
 * pin setting, e.g. a matrix pin by the SD card. -1 marks unused pins of
 * the matrix.
 */
static bool validPin(const Setting& setting, int32_t pin, std::string& error) {
  if (pin < 0) return true;
  if (!usablePin(pin, error)) return false;
  for (size_t i = 0; i < count; i++) {
    const Setting& other = all[i];
    if (&other == &setting || other.validate_number != &validPin) continue;
    if (pinAfterChanges(other) == pin) {
      error =
          "GPIO " + std::to_string(pin) + " is already used by " + other.path;
      return false;
    }
  }
  return true;
}

bool pinsFree(const char* prefix, std::string& error) {
  for (size_t i = 0; i < count; i++) {
    const Setting& setting = all[i];
    if (!setting.isPin() || strncmp(setting.path, prefix, strlen(prefix))) {
      continue;
    }
    int32_t pin = setting.number();
    if (pin < 0) continue;
    std::string reason;
    if (!usablePin(pin, reason)) {
      error = std::string(setting.path) + ": " + reason;
      return false;
    }
    for (size_t j = 0; j < count; j++) {
      const Setting& other = all[j];
      if (j == i || !other.isPin() || other.number() != pin) continue;
      error = "GPIO " + std::to_string(pin) + " is used by " + setting.path +
              " and " + other.path;
      return false;
    }
  }
  return true;
}

void setPendingPins(std::vector<std::pair<const Setting*, int32_t>> pins) {
  // Only pins that can be used at all, the others are rejected anyway
  std::string error;
  pending_pins.clear();
  for (const auto& [setting, pin] : pins) {
    if (setting->isPin() && setting->accepts(pin) && usablePin(pin, error)) {
      pending_pins.emplace_back(setting, pin);
    }
  }
  // Leave out changes to a pin used twice afterwards, until none is left
  bool removed = true;
  while (removed) {
    removed = false;
    for (auto it = pending_pins.begin(); it != pending_pins.end(); ++it) {
      if (!validPin(*it->first, it->second, error)) {
        pending_pins.erase(it);
        removed = true;
        break;
      }
    }
  }
}

void clearPendingPins() { pending_pins.clear(); }

// Options of the settings with a fixed set of values
const char* const DRIVER_OPTIONS[] = {matrix::DRIVER_HUB75,
                                      matrix::DRIVER_SM16380, nullptr};
const char* const SCAN_OPTIONS[] = {"32", "64", nullptr};
const char* const SD_SPEED_OPTIONS[] = {"4", "8", "10", "16", "20", nullptr};
const char* const LANES_OPTIONS[] = {matrix::LANES_SPLIT, matrix::LANES_FIRST,
                                     matrix::LANES_SECOND, nullptr};
const char* const ROW_B_OPTIONS[] = {matrix::ROW_B_LOW, matrix::ROW_B_PULSE,
                                     matrix::ROW_B_HIGH, matrix::ROW_B_SHORT, matrix::ROW_B_LATCH,
                                     nullptr};
const char* const REGISTERS_OPTIONS[] = {
    matrix::REGISTERS_DEFAULT, matrix::REGISTERS_HX6158,
    matrix::REGISTERS_HX6158H, matrix::REGISTERS_UNIFORM, nullptr};
const char* const PANEL_COUNT_Y_OPTIONS[] = {"1", nullptr};

// Switches, the label for off first
const char* const GIF_ORDER_OPTIONS[] = {mqtt::GIF_ORDER_SEQUENTIAL,
                                         mqtt::GIF_ORDER_RANDOM, nullptr};

// clang-format off
Setting all[] = {
  // Application configuration
  {"application/clock/colour/r", &clock::colour_r, 0, 255, NONE, "Red component of the clock colour"},
  {"application/clock/colour/g", &clock::colour_g, 0, 255, NONE, "Green component of the clock colour"},
  {"application/clock/colour/b", &clock::colour_b, 0, 255, NONE, "Blue component of the clock colour"},
  {"application/clock/format/time", &clock::format_time, 1, clock::time_format::MAX_FORMAT_LENGTH, NONE, "Format of the time in the syntax of strftime: %H hour (00-23), %I hour (01-12), %M minute, %S second, %p AM or PM, %% a %. - leaves out the leading zero, e.g. %-I:%M %p for 9:41 PM. Default %H:%M", nullptr, nullptr, &clock::time_format::valid},
  {"application/clock/font/time", &clock::font_time, 1, 31, NONE, "Font of the time, its size is set by font_size/time", nullptr, nullptr, nullptr, display::fonts::OPTIONS},
  {"application/clock/font_size/time", &clock::font_size_time, 0, 255, NONE, "Maximum height of the digits of the time in pixels, 0 for as large as fits the matrix. Each font comes in a few sizes, the largest one up to this height is used, smaller if the text doesn't fit the matrix."},
  {"application/clock/format/date", &clock::format_date, 1, clock::time_format::MAX_FORMAT_LENGTH, NONE, "Format of the date in the syntax of strftime: %d day, %m month, %y year (26), %Y year (2026), %b month (Dec), %B month (December), %a weekday (Thu), %A weekday (Thursday), %% a %. - leaves out the leading zero, e.g. %a %-d %b for Thu 24 Dec. Default %d.%b.%Y", nullptr, nullptr, &clock::time_format::valid},
  {"application/clock/font/date", &clock::font_date, 1, 31, NONE, "Font of the date, its size is set by font_size/date. The segment fonts show letters in their style, e.g. the month.", nullptr, nullptr, nullptr, display::fonts::OPTIONS},
  {"application/clock/font_size/date", &clock::font_size_date, 0, 255, NONE, "Maximum height of the digits of the date in pixels, 0 for as large as fits the matrix. Each font comes in a few sizes, the largest one up to this height is used, smaller if the text doesn't fit the matrix."},
  {"application/clock/show/time", &clock::show_time_s, clock::SHOW_MIN_S, clock::SHOW_MAX_S, NONE, "Seconds the time is shown, 0 skips it"},
  {"application/clock/show/date", &clock::show_date_s, clock::SHOW_MIN_S, clock::SHOW_MAX_S, NONE, "Seconds the date is shown, only while the time is known, 0 skips it"},
  {"application/clock/ntp/enable", &clock::ntp_enable, 0, 1, REBOOT, "Sync the time with a NTP server"},
  {"application/clock/ntp/server", &clock::ntp_server, 0, 63, REBOOT, "NTP server used to sync the time, e.g. a pool like pool.ntp.org. The fallback if DHCP offers one."},
  {"application/clock/ntp/secondary", &clock::ntp_secondary, 0, 63, REBOOT, "NTP server tried if the one above doesn't answer, e.g. another pool or a server in the network, empty for none. Left out if DHCP offers two servers."},
  {"application/clock/ntp/dhcp", &clock::ntp_dhcp, 0, 1, REBOOT, "Prefer the NTP servers offered by the DHCP server of the network (option 42, up to two), e.g. by the router"},
  {"application/clock/ntp/timezone", &clock::ntp_timezone, 0, 63, NONE, "POSIX timezone, e.g. CET-1CEST,M3.5.0,M10.5.0/3"},
  {"application/clock/ntp/interval", &clock::ntp_interval, 1, 1440, REBOOT, "Minutes between two NTP syncs"},
  {"application/gif/random", &sd::play_random, 0, 1, NONE, "Order in which the GIFs are played, sequential plays them in the order of the index", nullptr, nullptr, nullptr, GIF_ORDER_OPTIONS},
  {"application/sleep/enable", &sleep::enable, 0, 1, NONE, "Turn the matrix off between start and end, it stays reachable via MQTT and the web interface"},
  {"application/sleep/start", &sleep::start, sleep::TIME_LENGTH, sleep::TIME_LENGTH, NONE, "Local time the matrix turns off, e.g. 22:00", nullptr, nullptr, &sleep::validTime},
  {"application/sleep/end", &sleep::end, sleep::TIME_LENGTH, sleep::TIME_LENGTH, NONE, "Local time the matrix turns on again, e.g. 07:00", nullptr, nullptr, &sleep::validTime},
  {"application/sleep/deep", &sleep::deep, 0, 1, NONE, "Deep sleep the whole device instead, it is unreachable until the end. Needs a real time clock, power cycle to wake it up early."},

  // Bus configuration
  {"bus/i2c/pins/sda", &i2c::pins_sda, 0, PIN_MAX, REBOOT, "SDA pin of the STEMMA QT / Qwiic port", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"bus/i2c/pins/scl", &i2c::pins_scl, 0, PIN_MAX, REBOOT, "SCL pin of the STEMMA QT / Qwiic port", nullptr, nullptr, nullptr, nullptr, &validPin},

  // Display configuration
  {"display/matrix/driver", &matrix::driver, 1, 16, MATRIX, "Driver chips of the panels: hub75 for common panels, sm16380 for SM16380 S-PWM panels", nullptr, nullptr, nullptr, DRIVER_OPTIONS},
  {"display/matrix/sm16380/scan", &matrix::sm16380_scan, 32, 64, MATRIX, "SM16380 driver: scan lines of a panel, 32 or 64 (e.g. 32S or 64S on its label)", nullptr, nullptr, nullptr, SCAN_OPTIONS},
  {"display/matrix/sm16380/shift_rows", &matrix::sm16380_shift_rows, 0, 1, MATRIX, "SM16380 driver: the row driver is a shift register (e.g. SM5368, DP32020), needed for 1/64 scan"},
  {"display/matrix/sm16380/lanes", &matrix::sm16380_lanes, 1, 8, MATRIX, "SM16380 driver, 1/64 scan: split if R1 G1 B1 drive the left and R2 G2 B2 the right half of each panel, first or second if R1 G1 B1 or R2 G2 B2 drive the full width. Try first or second if only the first panel shows a picture.", nullptr, nullptr, nullptr, LANES_OPTIONS},
  {"display/matrix/sm16380/registers", &matrix::sm16380_registers, 1, 8, MATRIX, "SM16380 driver: register set of the chips, default (1/32 panels), hx6158 or hx6158h (P2.5 1/64 panels with these row drivers), or uniform (the red values of default for all colours, if green and blue stay dark)", nullptr, nullptr, nullptr, REGISTERS_OPTIONS},
  {"display/matrix/sm16380/row_shift", &matrix::sm16380_row_shift, matrix::ROW_SHIFT_MIN, matrix::ROW_SHIFT_MAX, MATRIX, "SM16380 driver: clock of a row (of 232) at which the next row is selected, 204 by default. Shift register row drivers get their A pulse in the middle of the clocks left until the next row starts."},
  {"display/matrix/sm16380/row_b", &matrix::sm16380_row_b, 1, 8, MATRIX, "SM16380 driver, shift register row drivers: B low all the time (low, default), pulsed from 2 clocks before A until A ends (pulse), high all the time (high), or high for 2 clocks with a 1-clock A pulse on the second, all falling together (short, as other HUB75 libraries drive the SM5368), or high from 2 clocks before A until 2 clocks after it (latch, as DMD_STM32 drives the SM5368), as some row drivers need. The SM5368 uses B as its OE (command) input, which idles high.", nullptr, nullptr, nullptr, ROW_B_OPTIONS},
  {"display/matrix/sm16380/row_a_inverted", &matrix::sm16380_row_a_inverted, 0, 1, MATRIX, "SM16380 driver, shift register row drivers: A idles high and pulses low (on) instead of idling low (off). The SM5368 uses A as its DCLK input, which idles high."},
  {"display/matrix/sm16380/seamless", &matrix::sm16380_seamless, 0, 1, MATRIX, "SM16380 driver: keep the panel lit while a picture is uploaded (on, default) or blank it for each upload, which also resyncs the rows of the panel (off)"},
  {"display/matrix/sm16380/swap_halves", &matrix::sm16380_swap_halves, 0, 1, MATRIX, "SM16380 driver: swap the left and right half of each panel with 1/64 scan"},
  {"display/matrix/sm16380/reverse_chain", &matrix::sm16380_reverse_chain, 0, 1, MATRIX, "SM16380 driver: reverse the order of the panels, if their pictures are swapped"},
  {"display/matrix/panel/resolution/x", &matrix::panel_res_x, 1, 255, MATRIX, "Horizontal pixels per panel"},
  {"display/matrix/panel/resolution/y", &matrix::panel_res_y, 1, 255, MATRIX, "Vertical pixels per panel"},
  {"display/matrix/panel/count/x", &matrix::panel_count_x, 1, 8, MATRIX, "Number of panels on the x axis"},
  {"display/matrix/panel/count/y", &matrix::panel_count_y, 1, 1, MATRIX, "Number of panels on the y axis, only 1 is supported", nullptr, nullptr, nullptr, PANEL_COUNT_Y_OPTIONS},
  {"display/matrix/pins/r1", &matrix::pins_r1, PIN_MIN, PIN_MAX, MATRIX, "HUB75 R1 pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/g1", &matrix::pins_g1, PIN_MIN, PIN_MAX, MATRIX, "HUB75 G1 pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/b1", &matrix::pins_b1, PIN_MIN, PIN_MAX, MATRIX, "HUB75 B1 pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/r2", &matrix::pins_r2, PIN_MIN, PIN_MAX, MATRIX, "HUB75 R2 pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/g2", &matrix::pins_g2, PIN_MIN, PIN_MAX, MATRIX, "HUB75 G2 pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/b2", &matrix::pins_b2, PIN_MIN, PIN_MAX, MATRIX, "HUB75 B2 pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/a", &matrix::pins_a, PIN_MIN, PIN_MAX, MATRIX, "HUB75 A pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/b", &matrix::pins_b, PIN_MIN, PIN_MAX, MATRIX, "HUB75 B pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/c", &matrix::pins_c, PIN_MIN, PIN_MAX, MATRIX, "HUB75 C pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/d", &matrix::pins_d, PIN_MIN, PIN_MAX, MATRIX, "HUB75 D pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/e", &matrix::pins_e, PIN_MIN, PIN_MAX, MATRIX, "HUB75 E pin, -1 for panels without it", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/lat", &matrix::pins_lat, PIN_MIN, PIN_MAX, MATRIX, "HUB75 LAT pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/oe", &matrix::pins_oe, PIN_MIN, PIN_MAX, MATRIX, "HUB75 OE pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/pins/clk", &matrix::pins_clk, PIN_MIN, PIN_MAX, MATRIX, "HUB75 CLK pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"display/matrix/brightness", &matrix::brightness, 0, 255, NONE, "Brightness of the matrix"},
  {"display/matrix/dimming/enable", &matrix::dimming_enable, 0, 1, NONE, "Dim the matrix based on the light sensor"},
  {"display/matrix/dimming/min", &matrix::dimming_min, 0, 255, NONE, "Brightness in the dark when a light sensor is connected"},

  // Network configuration
  {"network/mqtt/enable", &mqtt::enable, 0, 1, REBOOT, "Connect to a MQTT broker"},
  {"network/mqtt/server", &mqtt::server, 0, 63, REBOOT, "Hostname or IP of the MQTT broker"},
  {"network/mqtt/port", &mqtt::port, 1, 65535, REBOOT, "Port of the MQTT broker, usually 1883 or 8883 with TLS"},
  {"network/mqtt/tls", &mqtt::tls, 0, 1, REBOOT, "Connect using TLS (MQTTS), certificates are read from /certs/mqtt on the SD card"},
  {"network/mqtt/credentials/username", &mqtt::username, 0, 63, REBOOT, "MQTT username, empty for none"},
  {"network/mqtt/credentials/password", &mqtt::password, 0, 63, REBOOT | SECRET | TRANSIENT, "MQTT password, empty for none. Only kept in the internal flash.", &mqtt::stored_password, &mqtt::consumePassword},
  {"network/mqtt/credentials/stored_password", &mqtt::stored_password, 0, 63, HIDDEN | INTERNAL, "MQTT password, only kept in the internal flash"},
  {"network/mqtt/client/id", &mqtt::client_id, 0, 63, REBOOT, "MQTT client id, empty to derive it from the MAC"},
  {"network/wifi/ssid", &wifi::ssid, 0, 32, REBOOT, "Wi-Fi network, empty to use the setup portal"},
  {"network/wifi/password", &wifi::password, wifi::PASSWORD_MIN_LENGTH, wifi::PASSWORD_MAX_LENGTH, REBOOT | SECRET | TRANSIENT, "Wi-Fi password, empty for open networks. Only kept in the internal flash.", &wifi::stored_password, &wifi::consumePassword},
  {"network/wifi/stored_password", &wifi::stored_password, 0, 63, HIDDEN | INTERNAL, "Wi-Fi password, only kept in the internal flash"},
  {"network/dns/primary", &wifi::dns_primary, 0, 15, NONE, "Primary DNS server, an IPv4 address like 1.1.1.1. Replaces the one of DHCP, empty uses the one of DHCP.", nullptr, nullptr, &wifi::validDnsServer},
  {"network/dns/secondary", &wifi::dns_secondary, 0, 15, NONE, "Secondary DNS server, asked if the primary one doesn't answer. Replaces the one of DHCP, empty uses the one of DHCP.", nullptr, nullptr, &wifi::validDnsServer},
  {"network/web/username", &auth::username, 1, auth::USERNAME_MAX_LENGTH, NONE, "User of the web interface"},
  {"network/web/password", &auth::password, auth::PASSWORD_MIN_LENGTH, auth::PASSWORD_MAX_LENGTH, SECRET | TRANSIENT, "Password of the web interface, replaces the default password, empty restores it. Only a salted hash is stored.", &auth::password_hash, &auth::Auth::applyPassword},
  {"network/web/certificate/algorithm", &certificate::algorithm, 1, 16, REBOOT, "Key algorithm of the certificate. ECDSA P-256 is the fastest and as strong as RSA 3072, the larger keys slow down new connections, RSA 3072 and 4096 also take minutes to generate. A new certificate is generated on the next boot.", nullptr, nullptr, nullptr, certificate::KEY_ALGORITHM_NAMES},
  {"network/web/password_hash", &auth::password_hash, 0, 255, HIDDEN | INTERNAL, "Salted hash of the web interface password, empty uses the default password"},

  // Real time clock configuration
  {"rtc/enable", &rtc::enable, 0, 1, REBOOT, "Keep the time using a real time clock: a connected DS3231 or the onboard PCF85063 of the board"},

  // Sensor configuration
  {"sensor/climate/enable", &sensor::climate::enable, 0, 1, REBOOT, "Measure the temperature and humidity using the onboard SHTC3 of the board, if it has one"},
  {"sensor/climate/offset", &sensor::climate::offset, -100, 100, NONE, "Correction of the measured temperature in tenths of a degree, e.g. -30 for 3 degrees less, as the board warms up the sensor. The humidity is corrected to match."},
  {"sensor/light/enable", &light::enable, 0, 1, REBOOT, "Dim the matrix using a BH1750, LTR-303 or LTR-329 light sensor, if connected"},
  {"sensor/light/lux", &light::full_lux, 1, 65535, NONE, "Ambient light in lux at which the full brightness is used"},

  // Storage configuration
  {"storage/sd/pins/mosi", &sd::pins_mosi, 0, PIN_MAX, REBOOT, "SD card MOSI pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"storage/sd/pins/miso", &sd::pins_miso, 0, PIN_MAX, REBOOT, "SD card MISO pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"storage/sd/pins/clk", &sd::pins_clk, 0, PIN_MAX, REBOOT, "SD card CLK pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"storage/sd/pins/cs", &sd::pins_cs, 0, PIN_MAX, REBOOT, "SD card CS pin", nullptr, nullptr, nullptr, nullptr, &validPin},
  {"storage/sd/speed", &sd::speed_mhz, 4, 20, REBOOT, "SPI clock of the SD card in MHz. Faster reads the GIFs quicker, so short frames are shown on time. Lower it if the card isn't found or GIFs show errors, 4 works with every card and wiring.", nullptr, nullptr, nullptr, SD_SPEED_OPTIONS},

  // Update configuration
  {"update/url", &ota::manifest_url, 0, 255, NONE, "URL of the release manifest"},
  {"update/interval", &ota::check_interval, 0, 8760, NONE, "Hours between update checks, 0 only on boot"},
  {"update/auto", &ota::auto_install, 0, 1, NONE, "Install new firmware automatically"},
  {"update/verify", &ota::verify, 0, 1, NONE, "Verify https update servers using the public CAs and /certs/ca.crt"},
  {"update/allow_http", &ota::allow_http, 0, 1, NONE, "Also allow unencrypted http update servers, which can't be verified"},
};
// clang-format on

const size_t count = sizeof(all) / sizeof(all[0]);

/**
 * Function used to record the pins of the board. Run during static
 * initialization, after all[] in this file and before the configuration is
 * loaded in setup(), so the pin variables still hold their defaults: they are
 * constants, which are initialized before any code runs.
 */
static std::vector<std::pair<Setting*, int32_t>> boardPins() {
  std::vector<std::pair<Setting*, int32_t>> pins;
  for (size_t i = 0; i < count; i++) {
    if (all[i].isPin()) pins.emplace_back(&all[i], all[i].number());
  }
  return pins;
}

static const std::vector<std::pair<Setting*, int32_t>> BOARD_PINS = boardPins();

bool resetPinsToDefaults() {
  bool changed = false;
  for (const auto& [setting, pin] : BOARD_PINS) {
    if (setting->number() == pin) continue;
    std::visit(
        [pin](auto* target) {
          using T = std::remove_pointer_t<decltype(target)>;
          if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
            *target = static_cast<T>(pin);
          }
        },
        setting->value);
    changed = true;
  }
  return changed;
}

// The values of all settings before the configuration was loaded, in the
// order of all[]
using StoredValue = std::variant<bool, uint8_t, int8_t, uint16_t, std::string>;
static std::vector<StoredValue> defaults;

void captureDefaults() {
  if (!defaults.empty()) return;
  defaults.reserve(count);
  for (size_t i = 0; i < count; i++) {
    std::visit(
        [](auto* target) {
          using T = std::remove_pointer_t<decltype(target)>;
          defaults.emplace_back(std::in_place_type<T>, *target);
        },
        all[i].value);
  }
}

bool resetToDefaults() {
  if (defaults.size() != count) return false;
  for (size_t i = 0; i < count; i++) {
    std::visit(
        [i](auto* target) {
          using T = std::remove_pointer_t<decltype(target)>;
          *target = std::get<T>(defaults[i]);
        },
        all[i].value);
  }
  return true;
}

const char* Setting::name() const {
  const char* last = strrchr(path, '/');
  return last ? last + 1 : path;
}

bool Dependency::met() const {
  if (!path) return true;
  for (size_t i = 0; i < count; i++) {
    if (strcmp(all[i].path, path) != 0) continue;
    auto* text = std::get_if<std::string*>(&all[i].value);
    return text && **text == value;
  }
  return false;
}

bool Setting::hasFlag(Flags flag) const { return (flags & flag) != 0; }

std::string Setting::toString() const {
  if (const auto* text = std::get_if<std::string*>(&value)) {
    // Consumed when set, e.g. replaced by a hash, so there is nothing to show
    if (hasFlag(TRANSIENT)) return "(write only)";
    if ((*text)->empty()) return "(empty)";
    if (hasFlag(SECRET)) return "********";
    return **text;
  }
  if (const auto* flag = std::get_if<bool*>(&value)) {
    if (options) return options[**flag ? 1 : 0];
    return **flag ? "on" : "off";
  }
  return std::visit(
      [](auto* number) -> std::string {
        if constexpr (std::is_same_v<decltype(number), std::string*> ||
                      std::is_same_v<decltype(number), bool*>) {
          return "";
        } else {
          return std::to_string(static_cast<int32_t>(*number));
        }
      },
      value);
}

bool Setting::accepts(int32_t number) const {
  if (std::holds_alternative<bool*>(value)) return true;
  // Strings are only limited in length, a maximum of 0 means unlimited
  if (std::holds_alternative<std::string*>(value)) {
    if (number == 0 && hasFlag(TRANSIENT)) return true;
    return number >= min && (max == 0 || number <= max);
  }
  if (options) return isOption(std::to_string(number));
  return number >= min && number <= max;
}

bool Setting::isPin() const { return validate_number == &validPin; }

int32_t Setting::number() const {
  return std::visit(
      [](auto* target) -> int32_t {
        using T = std::remove_pointer_t<decltype(target)>;
        if constexpr (std::is_same_v<T, std::string> ||
                      std::is_same_v<T, bool>) {
          return 0;
        } else {
          return static_cast<int32_t>(*target);
        }
      },
      value);
}

bool Setting::isOption(const std::string& value) const {
  if (!options) return true;
  for (const char* const* option = options; *option; option++) {
    if (value == *option) return true;
  }
  return false;
}

std::string Setting::range() const {
  if (options) {
    std::string list;
    for (const char* const* option = options; *option; option++) {
      if (!list.empty()) list += "/";
      list += *option;
    }
    return list;
  }
  if (std::holds_alternative<bool*>(value)) return "on/off";
  if (std::holds_alternative<std::string*>(value)) {
    std::string length;
    if (min > 0 && max > 0) {
      length = std::to_string(min) + "-" + std::to_string(max) + " chars";
    } else if (max > 0) {
      length = "max " + std::to_string(max) + " chars";
    } else if (min > 0) {
      length = "min " + std::to_string(min) + " chars";
    }
    // Clearing is only possible without a minimum length
    if (hasFlag(TRANSIENT)) return length + ", - to remove";
    if (min > 0) return length;
    return length.empty() ? "- to clear" : length + ", - to clear";
  }
  return std::to_string(min) + "-" + std::to_string(max);
}

bool Setting::parse(const std::string& input, std::string& error) {
  if (auto* text = std::get_if<std::string*>(&value)) {
    std::string result = input == "-" ? "" : input;
    if (!accepts(result.length())) {
      error = "Invalid length, allowed is " + range();
      return false;
    }
    if (!isOption(result)) {
      error = "Expected " + range();
      return false;
    }
    if (validate && !result.empty() && !validate(result, error)) return false;
    **text = result;
    return true;
  }

  if (auto* flag = std::get_if<bool*>(&value)) {
    String lower = String(input.c_str());
    lower.toLowerCase();
    // The labels of the options, e.g. random, in addition to on and off
    if (options) {
      for (int i = 0; i < 2; i++) {
        String option = options[i];
        option.toLowerCase();
        if (lower == option) {
          **flag = i == 1;
          return true;
        }
      }
    }
    if (lower == "on" || lower == "true" || lower == "yes" || lower == "1") {
      **flag = true;
    } else if (lower == "off" || lower == "false" || lower == "no" ||
               lower == "0") {
      **flag = false;
    } else {
      error = "Expected " + range();
      return false;
    }
    return true;
  }

  char* end = nullptr;
  long number = strtol(input.c_str(), &end, 10);
  if (input.empty() || *end != '\0') {
    error = "Expected a number";
    return false;
  }
  if (!accepts(number)) {
    error = "Out of range, allowed is " + range();
    return false;
  }
  if (validate_number && !validate_number(*this, number, error)) return false;
  std::visit(
      [number](auto* target) {
        using T = std::remove_pointer_t<decltype(target)>;
        if constexpr (!std::is_same_v<T, std::string> &&
                      !std::is_same_v<T, bool>) {
          *target = static_cast<T>(number);
        }
      },
      value);
  return true;
}

}  // namespace storage::settings
