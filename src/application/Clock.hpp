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

#include <string>
#include <vector>

#include "rtc/Rtc.hpp"

namespace application::clock {

// POSIX timezone of central Europe, used by default
constexpr const char* DEFAULT_TIMEZONE = "CET-1CEST,M3.5.0,M10.5.0/3";
// Interval for correcting the drift of the system time using the RTC while
// no recent NTP sync is available, the RTC is far more accurate
constexpr uint32_t RTC_CORRECTION_INTERVAL_MS = 60 * 60 * 1000;
// Interval for checking the RTC while no time is known, e.g. if it gets
// plugged in or set by other means later on
constexpr uint32_t RTC_RETRY_INTERVAL_MS = 10000;
// The system time is only corrected from the RTC if it differs by at
// least this many seconds, as the RTC only offers full seconds
constexpr time_t RTC_CORRECTION_THRESHOLD_S = 2;
// The RTC is written at the start of a second, the time is synced if the
// next second starts within this window
constexpr uint32_t RTC_WRITE_WINDOW_US = 50000;
// Write the RTC anyway if the window was not hit within this time
constexpr uint32_t RTC_WRITE_TIMEOUT_MS = 5000;
// Interval for checking the NTP servers, e.g. for one offered by DHCP
constexpr uint32_t NTP_SERVER_CHECK_INTERVAL_MS = 1000;
// Range of years accepted when setting the time manually
constexpr int MIN_YEAR = 2024;
constexpr int MAX_YEAR = 2099;

// Seconds the time and the date are shown before the next screen, e.g.
// the GIFs, 0 skips the screen
constexpr uint16_t SHOW_MIN_S = 0;
constexpr uint16_t SHOW_MAX_S = 3600;
inline uint16_t show_time_s = 5;
inline uint16_t show_date_s = 5;
inline uint8_t colour_r = 231;
inline uint8_t colour_g = 103;
inline uint8_t colour_b = 3;
// Font families of the time and the date, IDs of display::fonts::FAMILIES
inline std::string font_time = "mono-bold";
inline std::string font_date = "mono-bold";
// 12 hour format instead of 24 hours, optionally with AM or PM after it
inline bool twelve_hour = false;
inline bool am_pm = false;
// Maximum height of the digits in pixels, 0 for as large as fits
inline uint8_t font_size_time = 0;
inline uint8_t font_size_date = 0;
inline bool ntp_enable = true;
inline std::string ntp_server = "pool.ntp.org";
// Tried if the server above doesn't answer, empty for none
inline std::string ntp_secondary;
// Prefer the NTP server offered by DHCP (option 42), the configured server
// is the fallback
inline bool ntp_dhcp = true;
// POSIX timezone string, see https://github.com/nayarsystems/posix_tz_db
inline std::string ntp_timezone = DEFAULT_TIMEZONE;
// Minutes between two syncs with the NTP server
inline uint16_t ntp_interval = 60;

/**
 * A NTP server SNTP uses, in the order it tries them
 */
struct NtpServer {
  // Name or IP address
  std::string address;
  // Offered by DHCP instead of configured
  bool dhcp;
  // Answered its last request
  bool answering;
  // Answered none of its last 8 requests, or wasn't asked yet
  bool silent;
};

/**
 * Source of the current system time
 */
enum class Source : uint8_t {
  // The time is unknown
  NONE,
  // Restored from the real time clock
  RTC,
  // Synced with the NTP server
  NTP,
  // Set manually, e.g. using the menu
  MANUAL,
};

/**
 * The clock keeps the system time in sync. With a real time clock
 * connected, the time is restored from it on boot, so it is available
 * without network. SNTP runs in the background and syncs the time as soon
 * as the network is available, every sync also updates the real time
 * clock. The time can also be set manually, which is useful for setups
 * without network access.
 *
 * The NTP servers offered by DHCP (option 42) are preferred. SNTP puts the
 * first one into the first slot and clears the others, so the second one,
 * read by network::dhcp_ntp, and the configured servers are put back
 * behind it as the fallbacks. SNTP moves on to the next slot if a server
 * doesn't answer. The configured servers are the primary and the secondary
 * server, names like pools or addresses. SNTP has three slots, so with two
 * servers of DHCP only the primary one fits.
 */
class Clock {
 private:
  // Copies of the configured servers, SNTP only keeps pointers to them
  std::string _server;
  std::string _secondary;
  // Optional, nullptr if no real time clock is connected
  rtc::Rtc* _rtc = nullptr;
  Source _source = Source::NONE;
  bool _source_changed = false;
  uint32_t _last_ntp_sync = 0;
  bool _rtc_write_pending = false;
  uint32_t _rtc_write_requested_at = 0;
  uint32_t _last_rtc_check = 0;
  uint32_t _last_server_check = 0;
  // Addresses of the NTP servers offered by DHCP, separated by commas,
  // empty without any
  std::string _dhcp_server;
  // Server of the last NTP sync, empty before the first one
  std::string _sync_server;
  bool _sync_server_dhcp = false;

  void setSource(Source source);
  bool restoreFromRtc(bool aligned);
  void writeRtc();
  bool ntpFresh() const;
  std::vector<const char*> configuredServers() const;
  void checkServers();
  void updateSyncServer();

 public:
  static void acceptDhcpServers();
  void begin(rtc::Rtc* rtc);
  bool loop();
  bool set(time_t utc);
  bool syncNow();
  static bool parse(const std::string& input, time_t& utc, std::string& error);
  static void applyTimezone();
  static const char* sourceName(Source source);
  bool synced() const;
  Source source() const;
  const std::string& syncServer() const;
  bool syncServerFromDhcp() const;
  const std::string& dhcpServer() const;
  static std::vector<NtpServer> servers();
  String format(const char* format) const;
  // The time as shown on the matrix, in the 24 or 12 hour format
  String formatTime() const;
};

}  // namespace application::clock
