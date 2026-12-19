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
#include <sys/time.h>

#include <memory>

#include "bus/I2c.hpp"

namespace rtc {

// Use the real time clock if one is connected
inline bool enable = true;

// The temperature is converted every 64 seconds, RTCs without one are
// checked at the same interval
constexpr uint32_t CHECK_INTERVAL_MS = 60000;
// Time between attempts to reach a RTC that stopped responding
constexpr uint32_t RETRY_INTERVAL_MS = 10000;
// Times before this one are treated as invalid, 2024-01-01 00:00:00 UTC
constexpr time_t MIN_VALID_TIME = 1704067200;

/**
 * Date and time as stored by the RTCs, in UTC
 */
struct Calendar {
  uint8_t second;
  uint8_t minute;
  uint8_t hour;
  uint8_t day;
  // 1 to 12
  uint8_t month;
  uint16_t year;
  // 0 (Sunday) to 6
  uint8_t weekday;
};

uint8_t fromBcd(uint8_t value);
uint8_t toBcd(uint8_t value);
// Converts the calendar to seconds since the epoch, false for invalid dates
bool toUtc(const Calendar& calendar, time_t& utc);
Calendar fromUtc(time_t utc);

/**
 * A real time clock keeping the time while the device is powered off, using
 * its backup battery. The time is stored in UTC, so it does not depend on
 * the timezone. Its bus needs to be started beforehand.
 */
class Rtc {
 protected:
  bus::i2c::I2c& _bus;
  bool _responding = false;
  // Whether the RTC holds a valid time, false after it lost power
  bool _valid = false;
  // NAN without a sensor, until the first reading and while the RTC is not
  // responding
  float _temperature = NAN;
  uint32_t _last_attempt = 0;
  bool _lost_at_power_on = false;

  // Reads the state of the RTC and makes sure it keeps running, sets
  // _valid. False if it doesn't respond.
  virtual bool configure() = 0;
  // Reads the date, sets _valid. False if it doesn't respond.
  virtual bool readCalendar(Calendar& calendar) = 0;
  // Reads the raw seconds register, which changes with every second
  virtual bool readSeconds(uint8_t& seconds) = 0;
  // RTCs with a temperature sensor only
  virtual bool readTemperature(float& temperature);
  void lost();

 public:
  explicit Rtc(bus::i2c::I2c& bus);
  virtual ~Rtc() = default;
  // Model, e.g. "DS3231"
  virtual const char* name() const = 0;
  virtual uint8_t address() const = 0;
  bus::i2c::I2c& bus() const;
  virtual bool hasTemperature() const;
  // Checks if the RTC responds, without logging
  bool probe();
  bool loop();
  bool read(time_t& utc);
  bool readAligned(struct timeval& now);
  // Sets the time, it should be called right at the start of the second
  virtual bool write(time_t utc) = 0;
  bool responding() const;
  bool valid() const;
  float temperature() const;
  // Whether the RTC had lost its time when the device was powered on, e.g.
  // as its battery is empty or missing. Kept across restarts, a restart
  // without a power loss tells nothing about the battery.
  bool lostAtPowerOn() const;
  friend std::unique_ptr<Rtc> find();
};

/**
 * Function used to search for a real time clock: a DS3231 on the external
 * bus, which is the more accurate one, then the onboard PCF85063 of the
 * board. Only started buses are searched.
 *
 * @return nullptr if none was found
 */
std::unique_ptr<Rtc> find();

}  // namespace rtc
