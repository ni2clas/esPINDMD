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

#include "rtc/Rtc.hpp"

namespace rtc {

namespace ds3231 {
constexpr uint8_t ADDRESS = 0x68;
// Registers, see the datasheet
constexpr uint8_t REG_SECONDS = 0x00;
constexpr uint8_t REG_CONTROL = 0x0E;
constexpr uint8_t REG_STATUS = 0x0F;
constexpr uint8_t REG_TEMPERATURE = 0x11;
// Oscillator stop flag, set if the time stopped, e.g. without a battery
constexpr uint8_t STATUS_OSF = 0x80;
// Disables the oscillator while running on the battery if set
constexpr uint8_t CONTROL_EOSC = 0x80;
constexpr uint8_t MONTH_CENTURY = 0x80;
constexpr uint8_t HOUR_12H = 0x40;
constexpr uint8_t HOUR_PM = 0x20;
}  // namespace ds3231

/**
 * DS3231 real time clock, e.g. the Adafruit DS3231 Precision RTC connected
 * to the STEMMA QT port. Temperature compensated, so it is the most
 * accurate one.
 */
class Ds3231 : public Rtc {
 protected:
  bool configure() override;
  bool readCalendar(Calendar& calendar) override;
  bool readSeconds(uint8_t& seconds) override;
  bool readTemperature(float& temperature) override;

 public:
  using Rtc::Rtc;
  const char* name() const override;
  uint8_t address() const override;
  bool hasTemperature() const override;
  bool write(time_t utc) override;
};

}  // namespace rtc
