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

namespace pcf85063 {
constexpr uint8_t ADDRESS = 0x51;
// Registers, see the datasheet of the PCF85063A
constexpr uint8_t REG_CONTROL_1 = 0x00;
constexpr uint8_t REG_SECONDS = 0x04;
// Seconds up to and including the years
constexpr size_t TIME_REGISTER_COUNT = 7;
// Holds the prescaler in reset, the time doesn't advance while it is set
constexpr uint8_t CONTROL_1_STOP = 0x20;
// 12 hour mode if set
constexpr uint8_t CONTROL_1_12_24 = 0x02;
// Oscillator stop flag in the seconds register, set if the time stopped,
// e.g. without a battery. Cleared by writing the seconds.
constexpr uint8_t SECONDS_OS = 0x80;
constexpr uint8_t HOUR_PM = 0x20;
// The first second after releasing STOP passes after 0.507813 to 0.507935
// seconds, so STOP is released this long after the start of the second
constexpr uint32_t STOP_RELEASE_MS = 492;
}  // namespace pcf85063

/**
 * PCF85063 real time clock, e.g. the onboard one of the Waveshare
 * ESP32-S3-RGB-Matrix. Its time is kept by the battery connected to the
 * board. It has no temperature sensor.
 */
class Pcf85063 : public Rtc {
 protected:
  bool configure() override;
  bool readCalendar(Calendar& calendar) override;
  bool readSeconds(uint8_t& seconds) override;

 public:
  using Rtc::Rtc;
  const char* name() const override;
  uint8_t address() const override;
  bool write(time_t utc) override;
};

}  // namespace rtc
