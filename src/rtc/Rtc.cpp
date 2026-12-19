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

#include "Rtc.hpp"

#include <esp_attr.h>
#include <esp_system.h>
#include <time.h>

#include "rtc/Ds3231.hpp"
#include "rtc/Pcf85063.hpp"

namespace rtc {

// Maximum time to wait for the next second when reading aligned
constexpr uint32_t ALIGN_TIMEOUT_MS = 1100;

uint8_t fromBcd(uint8_t value) { return (value >> 4) * 10 + (value & 0x0F); }

uint8_t toBcd(uint8_t value) { return ((value / 10) << 4) | (value % 10); }

/**
 * Function used to convert a date to the days since 1970-01-01, as newlib
 * offers no timegm. See https://howardhinnant.github.io/date_algorithms.html
 */
static int64_t daysFromCivil(int32_t year, uint32_t month, uint32_t day) {
  year -= month <= 2;
  const int32_t era = (year >= 0 ? year : year - 399) / 400;
  const uint32_t yoe = static_cast<uint32_t>(year - era * 400);
  const uint32_t doy =
      (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
  const uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) -
         719468;
}

bool toUtc(const Calendar& calendar, time_t& utc) {
  int64_t days = daysFromCivil(calendar.year, calendar.month, calendar.day);
  utc = static_cast<time_t>(days * 86400 + calendar.hour * 3600 +
                            calendar.minute * 60 + calendar.second);
  // Converting back detects invalid dates, e.g. the 31st of February
  Calendar check = fromUtc(utc);
  return check.second == calendar.second && check.minute == calendar.minute &&
         check.hour == calendar.hour && check.day == calendar.day &&
         check.month == calendar.month && check.year == calendar.year;
}

Calendar fromUtc(time_t utc) {
  struct tm time;
  gmtime_r(&utc, &time);
  return {static_cast<uint8_t>(time.tm_sec),
          static_cast<uint8_t>(time.tm_min),
          static_cast<uint8_t>(time.tm_hour),
          static_cast<uint8_t>(time.tm_mday),
          static_cast<uint8_t>(time.tm_mon + 1),
          static_cast<uint16_t>(time.tm_year + 1900),
          static_cast<uint8_t>(time.tm_wday)};
}

Rtc::Rtc(bus::i2c::I2c& bus) : _bus(bus) {}

bool Rtc::readTemperature(float&) { return false; }

bool Rtc::hasTemperature() const { return false; }

void Rtc::lost() {
  Serial.println("RTC: The real time clock stopped responding");
  _responding = false;
  _temperature = NAN;
}

bool Rtc::probe() {
  if (!configure()) return false;
  _last_attempt = millis();
  float temperature;
  if (readTemperature(temperature)) _temperature = temperature;
  return true;
}

/**
 * Function used to read the time
 *
 * @param utc Seconds since the epoch in UTC
 * @return false if the RTC is not responding or holds no valid time
 */
bool Rtc::read(time_t& utc) {
  if (!_responding) return false;
  Calendar calendar;
  if (!readCalendar(calendar)) {
    lost();
    return false;
  }
  if (!_valid) return false;
  if (!toUtc(calendar, utc) || utc < MIN_VALID_TIME) {
    _valid = false;
    return false;
  }
  return true;
}

/**
 * Function used to read the time right after the seconds changed, as the
 * RTC only provides full seconds. Blocks for up to a second.
 *
 * @param now Time with an accuracy of a few milliseconds
 */
bool Rtc::readAligned(struct timeval& now) {
  uint8_t start;
  if (!_responding || !readSeconds(start)) return false;
  uint32_t begin = millis();
  uint8_t seconds = start;
  while (seconds == start && millis() - begin < ALIGN_TIMEOUT_MS) {
    delay(2);
    if (!readSeconds(seconds)) break;
  }
  time_t utc;
  if (!read(utc)) return false;
  now.tv_sec = utc;
  // Without a change the position within the second is unknown
  now.tv_usec = seconds != start ? 0 : 500000;
  return true;
}

/**
 * Function used to read the temperature periodically, to check that the
 * RTC still responds and to reconnect to a RTC that stopped responding.
 * Needs to be called frequently.
 *
 * @return true if the temperature changed or the RTC stopped responding
 */
bool Rtc::loop() {
  uint32_t interval = _responding ? CHECK_INTERVAL_MS : RETRY_INTERVAL_MS;
  if (millis() - _last_attempt < interval) return false;
  _last_attempt = millis();

  if (!_responding) {
    if (!configure()) return false;
    Serial.println("RTC: The real time clock is responding again");
    if (!hasTemperature()) return true;
  } else if (!hasTemperature()) {
    if (configure()) return false;
    lost();
    return true;
  }

  float temperature;
  if (!readTemperature(temperature)) {
    lost();
    return true;
  }
  bool changed = temperature != _temperature;
  _temperature = temperature;
  return changed;
}

bus::i2c::I2c& Rtc::bus() const { return _bus; }

bool Rtc::responding() const { return _responding; }

bool Rtc::valid() const { return _responding && _valid; }

bool Rtc::lostAtPowerOn() const { return _lost_at_power_on; }

// Whether the RTC lost its time at the last power on, kept in memory that
// survives restarts and deep sleep. The marker tells it apart from the
// random content after a power on.
constexpr uint32_t POWER_ON_MARKER = 0x52544331;
RTC_NOINIT_ATTR static uint32_t power_on_marker;
RTC_NOINIT_ATTR static bool lost_at_power_on;

float Rtc::temperature() const { return _temperature; }

std::unique_ptr<Rtc> find() {
  Serial.println("RTC: Initializing the real time clock component...");
  std::unique_ptr<Rtc> found;
  bus::i2c::I2c& external = bus::i2c::external();
  bus::i2c::I2c* internal = bus::i2c::internal();
  // A PCF85063 isn't searched on the external bus, its address is also used
  // by EEPROMs, which it would write to
  if (external.started()) found = std::make_unique<Ds3231>(external);
  if (found && !found->probe()) found.reset();
  if (!found && internal && internal->started()) {
    found = std::make_unique<Pcf85063>(*internal);
    if (!found->probe()) found.reset();
  }
  if (!found) {
    Serial.println("RTC: No real time clock found, continuing without it");
    return nullptr;
  }
  Serial.printf("RTC: Found a %s at 0x%02X on the %s bus\r\n", found->name(),
                found->address(), found->bus().name());
  bool power_on = esp_reset_reason() == ESP_RST_POWERON ||
                  power_on_marker != POWER_ON_MARKER;
  // A restart keeps the state of the power on, a time lost since then,
  // e.g. on a brownout, counts as well
  found->_lost_at_power_on = !found->valid() || (!power_on && lost_at_power_on);
  lost_at_power_on = found->_lost_at_power_on;
  power_on_marker = POWER_ON_MARKER;
  if (!found->valid()) {
    Serial.println(
        "RTC: The RTC lost its time, check the battery. It is set on the "
        "next NTP sync or manually using the menu");
  }
  return found;
}

}  // namespace rtc
