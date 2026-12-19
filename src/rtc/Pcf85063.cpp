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

#include "Pcf85063.hpp"

namespace rtc {

using namespace pcf85063;

const char* Pcf85063::name() const { return "PCF85063"; }

uint8_t Pcf85063::address() const { return ADDRESS; }

/**
 * Function used to check the state of the RTC. A STOP left set, e.g. by a
 * reset while setting the time, is released so the time advances again.
 */
bool Pcf85063::configure() {
  uint8_t control;
  uint8_t seconds;
  _responding = _bus.readRegisters(ADDRESS, REG_CONTROL_1, &control, 1) &&
                _bus.readRegisters(ADDRESS, REG_SECONDS, &seconds, 1);
  if (!_responding) return false;
  if (control & CONTROL_1_STOP) {
    control &= ~CONTROL_1_STOP;
    _bus.writeRegisters(ADDRESS, REG_CONTROL_1, &control, 1);
    // The time stood still for an unknown time
    _valid = false;
    return true;
  }
  _valid = (seconds & SECONDS_OS) == 0;
  return true;
}

bool Pcf85063::readSeconds(uint8_t& seconds) {
  if (!_bus.readRegisters(ADDRESS, REG_SECONDS, &seconds, 1)) return false;
  seconds &= ~SECONDS_OS;
  return true;
}

bool Pcf85063::readCalendar(Calendar& calendar) {
  uint8_t control;
  uint8_t reg[TIME_REGISTER_COUNT];
  // The time registers are read in one access, which keeps them consistent
  if (!_bus.readRegisters(ADDRESS, REG_CONTROL_1, &control, 1) ||
      !_bus.readRegisters(ADDRESS, REG_SECONDS, reg, sizeof(reg))) {
    return false;
  }
  _valid = (reg[0] & SECONDS_OS) == 0 && (control & CONTROL_1_STOP) == 0;
  calendar.second = fromBcd(reg[0] & 0x7F);
  calendar.minute = fromBcd(reg[1] & 0x7F);
  if (control & CONTROL_1_12_24) {
    // Only written in 24 hour mode, but other software might use 12 hours
    calendar.hour = fromBcd(reg[2] & 0x1F) % 12 + ((reg[2] & HOUR_PM) ? 12 : 0);
  } else {
    calendar.hour = fromBcd(reg[2] & 0x3F);
  }
  calendar.day = fromBcd(reg[3] & 0x3F);
  calendar.weekday = reg[4] & 0x07;
  calendar.month = fromBcd(reg[5] & 0x1F);
  // No century, the leap years are right from 2000 to 2099
  calendar.year = 2000 + fromBcd(reg[6]);
  return true;
}

/**
 * Function used to set the time. The time is written while STOP holds the
 * prescaler in reset, STOP is released so the next second starts one second
 * after the call. Blocks for half a second.
 *
 * @param utc Seconds since the epoch in UTC, the second that just started
 */
bool Pcf85063::write(time_t utc) {
  uint32_t start = millis();
  if (!_responding) return false;
  Calendar calendar = fromUtc(utc);
  if (calendar.year < 2000 || calendar.year > 2099) return false;
  uint8_t control;
  if (!_bus.readRegisters(ADDRESS, REG_CONTROL_1, &control, 1)) {
    Serial.println("RTC: Failed to set the time");
    return false;
  }
  // Always written in 24 hour mode
  control &= ~CONTROL_1_12_24;
  uint8_t stopped = control | CONTROL_1_STOP;
  uint8_t running = control & ~CONTROL_1_STOP;
  uint8_t reg[TIME_REGISTER_COUNT] = {
      // Writing the seconds without OS marks the time as valid again
      toBcd(calendar.second),     toBcd(calendar.minute), toBcd(calendar.hour),
      toBcd(calendar.day),        calendar.weekday,       toBcd(calendar.month),
      toBcd(calendar.year % 100),
  };
  bool ok = _bus.writeRegisters(ADDRESS, REG_CONTROL_1, &stopped, 1) &&
            _bus.writeRegisters(ADDRESS, REG_SECONDS, reg, sizeof(reg));
  uint32_t elapsed = millis() - start;
  if (elapsed < STOP_RELEASE_MS) delay(STOP_RELEASE_MS - elapsed);
  // Released even if writing failed, the time would stand still otherwise
  ok = _bus.writeRegisters(ADDRESS, REG_CONTROL_1, &running, 1) && ok;
  if (!ok) {
    Serial.println("RTC: Failed to set the time");
    return false;
  }
  _valid = true;
  return true;
}

}  // namespace rtc
