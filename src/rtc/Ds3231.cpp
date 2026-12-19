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

#include "Ds3231.hpp"

namespace rtc {

using namespace ds3231;

// Number of registers from the seconds up to and including the status
constexpr size_t REGISTER_COUNT = REG_STATUS + 1;

const char* Ds3231::name() const { return "DS3231"; }

uint8_t Ds3231::address() const { return ADDRESS; }

bool Ds3231::hasTemperature() const { return true; }

/**
 * Function used to check the state of the RTC and to make sure its
 * oscillator keeps running on the battery
 */
bool Ds3231::configure() {
  uint8_t reg[2];
  _responding = _bus.readRegisters(ADDRESS, REG_CONTROL, reg, sizeof(reg));
  if (!_responding) return false;
  if (reg[0] & CONTROL_EOSC) {
    uint8_t control = reg[0] & ~CONTROL_EOSC;
    _bus.writeRegisters(ADDRESS, REG_CONTROL, &control, 1);
  }
  _valid = (reg[1] & STATUS_OSF) == 0;
  return true;
}

bool Ds3231::readTemperature(float& temperature) {
  uint8_t reg[2];
  if (!_bus.readRegisters(ADDRESS, REG_TEMPERATURE, reg, sizeof(reg))) {
    return false;
  }
  // Two's complement with a resolution of 0.25 °C
  temperature = static_cast<int8_t>(reg[0]) + (reg[1] >> 6) * 0.25f;
  return true;
}

bool Ds3231::readSeconds(uint8_t& seconds) {
  return _bus.readRegisters(ADDRESS, REG_SECONDS, &seconds, 1);
}

bool Ds3231::readCalendar(Calendar& calendar) {
  uint8_t reg[REGISTER_COUNT];
  if (!_bus.readRegisters(ADDRESS, REG_SECONDS, reg, sizeof(reg))) {
    return false;
  }
  _valid = (reg[REG_STATUS] & STATUS_OSF) == 0;
  calendar.second = fromBcd(reg[0] & 0x7F);
  calendar.minute = fromBcd(reg[1] & 0x7F);
  if (reg[2] & HOUR_12H) {
    // Only written in 24 hour mode, but other software might use 12 hours
    calendar.hour = fromBcd(reg[2] & 0x1F) % 12 + ((reg[2] & HOUR_PM) ? 12 : 0);
  } else {
    calendar.hour = fromBcd(reg[2] & 0x3F);
  }
  calendar.weekday = (reg[3] & 0x07) % 7;
  calendar.day = fromBcd(reg[4] & 0x3F);
  calendar.month = fromBcd(reg[5] & 0x1F);
  calendar.year = 2000 + fromBcd(reg[6]) + ((reg[5] & MONTH_CENTURY) ? 100 : 0);
  return true;
}

/**
 * Function used to set the time, the internal countdown restarts with the
 * write, so it should happen right at the start of the given second
 *
 * @param utc Seconds since the epoch in UTC
 */
bool Ds3231::write(time_t utc) {
  if (!_responding) return false;
  Calendar calendar = fromUtc(utc);
  if (calendar.year < 2000 || calendar.year > 2199) return false;
  uint8_t reg[] = {
      toBcd(calendar.second),
      toBcd(calendar.minute),
      // Always written in 24 hour mode
      toBcd(calendar.hour),
      static_cast<uint8_t>(calendar.weekday + 1),
      toBcd(calendar.day),
      static_cast<uint8_t>(toBcd(calendar.month) |
                           (calendar.year >= 2100 ? MONTH_CENTURY : 0)),
      toBcd(calendar.year % 100),
  };
  uint8_t status;
  bool ok = _bus.writeRegisters(ADDRESS, REG_SECONDS, reg, sizeof(reg)) &&
            _bus.readRegisters(ADDRESS, REG_STATUS, &status, 1);
  if (ok) {
    // Marks the time as valid again
    status &= ~STATUS_OSF;
    ok = _bus.writeRegisters(ADDRESS, REG_STATUS, &status, 1);
  }
  if (!ok) {
    Serial.println("RTC: Failed to set the time");
    return false;
  }
  _valid = true;
  return true;
}

}  // namespace rtc
