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

#include "Clock.hpp"

#include <esp_netif.h>
#include <esp_sntp.h>
#include <lwip/ip_addr.h>
#include <sys/time.h>
#include <time.h>

#include "network/DhcpNtp.hpp"

namespace application::clock {

// Set by SNTP on every sync. The callback runs in the network task, so the
// sync is only flagged here and handled in the main loop, which also keeps
// all I2C accesses in the main loop.
static volatile bool ntp_synced = false;

static void onTimeSynced(struct timeval*) { ntp_synced = true; }

/**
 * Function used to detect the timezone names older configurations used,
 * e.g. "Europe/Berlin". POSIX timezones contain a slash only in their
 * daylight saving rules after the first comma, e.g. the "/3" of
 * "CET-1CEST,M3.5.0,M10.5.0/3", names have it before any comma.
 */
static bool isTimezoneName(const std::string& timezone) {
  size_t slash = timezone.find('/');
  return slash != std::string::npos && slash < timezone.find(',');
}

/**
 * Function used to accept the NTP server offered by DHCP, needs to be
 * called before the Wi-Fi connects, as the offer is only taken from the
 * lease. Without it, the server would only be known after the lease is
 * renewed.
 */
void Clock::acceptDhcpServers() {
  if (!ntp_enable || !ntp_dhcp) return;
  // SNTP runs in the network task, which is started here if it isn't yet
  esp_netif_init();
  esp_sntp_servermode_dhcp(true);
}

/**
 * Function used to initialize the clock, needs to be called after the
 * Wi-Fi component is initialized
 *
 * @param rtc Real time clock, nullptr if none is connected
 */
void Clock::begin(rtc::Rtc* rtc) {
  Serial.println("Clock: Initializing the clock component...");
  _rtc = rtc;
  // Older configurations used timezone names, which are not supported
  if (isTimezoneName(ntp_timezone)) {
    Serial.printf("Clock: %s is not a POSIX timezone, using %s instead\r\n",
                  ntp_timezone.c_str(), DEFAULT_TIMEZONE);
    ntp_timezone = DEFAULT_TIMEZONE;
  }
  applyTimezone();

  if (_rtc && restoreFromRtc(true)) {
    Serial.printf("Clock: Restored the time from the RTC: %s\r\n",
                  format("%Y-%m-%d %H:%M:%S %Z").c_str());
  }
  _last_rtc_check = millis();

  if (ntp_enable) {
    _server = ntp_server;
    _secondary = ntp_secondary;
    if (_secondary.empty()) {
      Serial.printf("Clock: Syncing with NTP server: %s\r\n", _server.c_str());
    } else {
      Serial.printf("Clock: Syncing with NTP servers: %s, %s\r\n",
                    _server.c_str(), _secondary.c_str());
    }
    sntp_set_time_sync_notification_cb(onTimeSynced);
    sntp_set_sync_interval(ntp_interval * 60UL * 1000UL);
    if (esp_sntp_enabled()) esp_sntp_stop();
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    // The lease may already have offered a server, the configured one goes
    // behind it then
    checkServers();
    _last_server_check = millis();
    // Starts syncing in the background, the timezone was applied above
    esp_sntp_init();
  } else {
    Serial.println("Clock: NTP is disabled, set the time using the menu");
  }
  Serial.println("Clock: Initialized the clock component!");
}

/**
 * Function used to handle NTP syncs and to keep the system time and the
 * RTC in sync. Needs to be called frequently.
 *
 * @return true if the source of the time changed
 */
bool Clock::loop() {
  if (ntp_enable &&
      millis() - _last_server_check >= NTP_SERVER_CHECK_INTERVAL_MS) {
    _last_server_check = millis();
    checkServers();
  }
  if (ntp_synced) {
    ntp_synced = false;
    updateSyncServer();
    if (_source != Source::NTP) {
      Serial.printf("Clock: Synced the time with NTP server %s%s: %s\r\n",
                    _sync_server.c_str(), _sync_server_dhcp ? " (DHCP)" : "",
                    format("%Y-%m-%d %H:%M:%S %Z").c_str());
    }
    setSource(Source::NTP);
    _last_ntp_sync = millis();
    // Keep the RTC accurate, as it is used while there is no network
    if (_rtc) {
      _rtc_write_pending = true;
      _rtc_write_requested_at = millis();
    }
  }
  if (_rtc_write_pending) writeRtc();

  // The system time drifts far more than the RTC, so it gets corrected
  // while there is no recent NTP sync
  uint32_t interval = _source == Source::NONE ? RTC_RETRY_INTERVAL_MS
                                              : RTC_CORRECTION_INTERVAL_MS;
  if (_rtc && !ntpFresh() && millis() - _last_rtc_check >= interval) {
    _last_rtc_check = millis();
    if (restoreFromRtc(false)) {
      Serial.printf("Clock: Corrected the time using the RTC: %s\r\n",
                    format("%Y-%m-%d %H:%M:%S %Z").c_str());
    }
  }

  bool changed = _source_changed;
  _source_changed = false;
  return changed;
}

/**
 * Function used to list the configured NTP servers in the order they are
 * tried, empty ones are left out
 */
std::vector<const char*> Clock::configuredServers() const {
  std::vector<const char*> names;
  if (!_server.empty()) names.push_back(_server.c_str());
  if (!_secondary.empty()) names.push_back(_secondary.c_str());
  return names;
}

/**
 * Function used to put the servers offered by DHCP first, followed by the
 * configured ones as the fallbacks. A new lease replaces all servers with
 * the first offered one, or keeps them if it offers none, so the others
 * are put back behind it.
 */
void Clock::checkServers() {
  // Servers of DHCP are set by address, the configured ones by name
  ip_addr_t first = *esp_sntp_getserver(0);
  bool from_dhcp =
      ntp_dhcp && !esp_sntp_getservername(0) && !ip_addr_isany(&first);
  char text[IPADDR_STRLEN_MAX];
  std::string dhcp_servers;
  uint8_t slot = 0;
  if (from_dhcp) {
    dhcp_servers = ipaddr_ntoa_r(&first, text, sizeof(text));
    slot = 1;
    // SNTP only gets the first server of the lease, the others follow it.
    // The lease read has to be the one SNTP got its server from.
    ip4_addr_t offered[network::dhcp_ntp::MAX_SERVERS];
    size_t count = network::dhcp_ntp::servers(offered);
    ip_addr_t offered_first;
    if (count) ip_addr_copy_from_ip4(offered_first, offered[0]);
    if (count && !ip_addr_eq(&offered_first, &first)) count = 0;
    for (size_t i = 1; i < count && slot < SNTP_MAX_SERVERS; i++, slot++) {
      ip_addr_t address;
      ip_addr_copy_from_ip4(address, offered[i]);
      if (esp_sntp_getservername(slot) ||
          !ip_addr_eq(esp_sntp_getserver(slot), &address)) {
        esp_sntp_setserver(slot, &address);
      }
      dhcp_servers += ", ";
      dhcp_servers += ipaddr_ntoa_r(&address, text, sizeof(text));
    }
  }
  // SNTP only keeps a pointer to the name, so it is compared by pointer.
  // Configured servers that don't fit behind the ones of DHCP are left out.
  std::string fallbacks;
  for (const char* name : configuredServers()) {
    if (slot >= SNTP_MAX_SERVERS) break;
    if (esp_sntp_getservername(slot) != name) {
      esp_sntp_setservername(slot, name);
    }
    slot++;
    if (!fallbacks.empty()) fallbacks += ", ";
    fallbacks += name;
  }
  if (dhcp_servers != _dhcp_server) {
    _dhcp_server = dhcp_servers;
    if (from_dhcp) {
      Serial.printf(
          "Clock: Using NTP servers offered by DHCP: %s, fallback %s\r\n",
          _dhcp_server.c_str(), fallbacks.empty() ? "none" : fallbacks.c_str());
    }
  }
}

/**
 * Function used to find the server that answered the last request, which
 * is the one whose reachability register has the lowest bit set
 */
void Clock::updateSyncServer() {
  for (uint8_t slot = 0; slot < SNTP_MAX_SERVERS; slot++) {
    if (!(esp_sntp_getreachability(slot) & 1)) continue;
    const char* name = esp_sntp_getservername(slot);
    if (name) {
      _sync_server = name;
      _sync_server_dhcp = false;
    } else {
      ip_addr_t address = *esp_sntp_getserver(slot);
      char text[IPADDR_STRLEN_MAX];
      _sync_server = ipaddr_ntoa_r(&address, text, sizeof(text));
      _sync_server_dhcp = true;
    }
    return;
  }
}

/**
 * Function used to list the NTP servers in the order SNTP tries them,
 * thread safe
 */
std::vector<NtpServer> Clock::servers() {
  std::vector<NtpServer> list;
  if (!ntp_enable || !esp_sntp_enabled()) return list;
  for (uint8_t slot = 0; slot < SNTP_MAX_SERVERS; slot++) {
    NtpServer server;
    const char* name = esp_sntp_getservername(slot);
    if (name) {
      server.address = name;
      server.dhcp = false;
    } else {
      ip_addr_t address = *esp_sntp_getserver(slot);
      if (ip_addr_isany(&address)) continue;
      char text[IPADDR_STRLEN_MAX];
      server.address = ipaddr_ntoa_r(&address, text, sizeof(text));
      server.dhcp = true;
    }
    uint8_t reachability = esp_sntp_getreachability(slot);
    server.answering = reachability & 1;
    server.silent = reachability == 0;
    list.push_back(server);
  }
  return list;
}

void Clock::setSource(Source source) {
  if (source == _source) return;
  _source = source;
  _source_changed = true;
}

/**
 * Function used to check if the time was synced with NTP recently, two
 * missed syncs are tolerated
 */
bool Clock::ntpFresh() const {
  return _source == Source::NTP &&
         millis() - _last_ntp_sync < 2UL * ntp_interval * 60UL * 1000UL;
}

/**
 * Function used to set the system time from the RTC
 *
 * @param aligned Wait for the next second for an accurate time, blocks for
 *                up to a second
 * @return true if the system time was changed
 */
bool Clock::restoreFromRtc(bool aligned) {
  struct timeval rtc_time = {};
  if (aligned) {
    if (!_rtc->readAligned(rtc_time)) return false;
  } else {
    time_t utc;
    if (!_rtc->read(utc)) return false;
    rtc_time.tv_sec = utc;
    // The position within the second is unknown
    rtc_time.tv_usec = 500000;
  }
  // Small differences are within the accuracy of an unaligned read
  if (_source != Source::NONE && !aligned) {
    time_t difference = time(nullptr) - rtc_time.tv_sec;
    if (difference > -RTC_CORRECTION_THRESHOLD_S &&
        difference < RTC_CORRECTION_THRESHOLD_S) {
      return false;
    }
  }
  settimeofday(&rtc_time, nullptr);
  setSource(Source::RTC);
  return true;
}

/**
 * Function used to write the system time to the RTC. The RTC restarts its
 * second with the write, so the write is delayed until shortly before the
 * next second starts, unless that takes too long.
 */
void Clock::writeRtc() {
  struct timeval now;
  gettimeofday(&now, nullptr);
  uint32_t remaining_us = 1000000 - now.tv_usec;
  bool overdue = millis() - _rtc_write_requested_at >= RTC_WRITE_TIMEOUT_MS;
  if (remaining_us > RTC_WRITE_WINDOW_US && !overdue) return;

  _rtc_write_pending = false;
  time_t second = now.tv_sec;
  if (remaining_us <= RTC_WRITE_WINDOW_US) {
    delayMicroseconds(remaining_us);
    second++;
  } else if (now.tv_usec >= 500000) {
    second++;
  }
  if (_rtc->write(second)) Serial.println("Clock: Updated the RTC");
}

/**
 * Function used to set the time manually. The RTC is updated as well, so
 * the time is kept across reboots. With NTP enabled, the next sync
 * overrides the time again.
 *
 * @param utc Seconds since the epoch in UTC
 * @return true if the time was also stored in the RTC
 */
bool Clock::set(time_t utc) {
  struct timeval now = {utc, 0};
  settimeofday(&now, nullptr);
  setSource(Source::MANUAL);
  // The time was just set at the start of the second
  _rtc_write_pending = false;
  return _rtc && _rtc->write(utc);
}

/**
 * Function used to request a NTP sync, the result is handled in the loop
 *
 * @return false if NTP is disabled
 */
bool Clock::syncNow() {
  if (!ntp_enable) return false;
  sntp_restart();
  return true;
}

/**
 * Function used to parse a time entered by the user. Accepted are a local
 * date and time like "2026-11-20 14:30" or "2026-11-20 14:30:15", only a
 * local time like "14:30" which keeps the current date, as well as a UNIX
 * timestamp like "@1795000000", e.g. from date +@%s.
 *
 * @param utc Seconds since the epoch in UTC
 * @param error Reason if the input is invalid
 */
bool Clock::parse(const std::string& input, time_t& utc, std::string& error) {
  const char* text = input.c_str();

  if (text[0] == '@') {
    long long timestamp = 0;
    int consumed = 0;
    if (sscanf(text + 1, "%lld%n", &timestamp, &consumed) != 1 ||
        consumed == 0 || text[1 + consumed] != '\0') {
      error = "Expected a UNIX timestamp after the @";
      return false;
    }
    utc = static_cast<time_t>(timestamp);
  } else {
    struct tm local = {};
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    // The whole input needs to match, seconds are optional and either a
    // space or a T separates the date and the time
    int n = 0;
    bool date_time =
        (n = 0, sscanf(text, "%d-%d-%d%*1[ T]%d:%d:%d%n", &year, &month, &day,
                       &hour, &minute, &second, &n) == 6 &&
                    n > 0 && text[n] == '\0') ||
        (second = 0, n = 0,
         sscanf(text, "%d-%d-%d%*1[ T]%d:%d%n", &year, &month, &day, &hour,
                &minute, &n) == 5 &&
             n > 0 && text[n] == '\0');
    bool time_only =
        !date_time &&
        ((n = 0, sscanf(text, "%d:%d:%d%n", &hour, &minute, &second, &n) == 3 &&
                     n > 0 && text[n] == '\0') ||
         (second = 0, n = 0,
          sscanf(text, "%d:%d%n", &hour, &minute, &n) == 2 && n > 0 &&
              text[n] == '\0'));
    if (time_only) {
      // The date is taken from the current local time
      time_t now = time(nullptr);
      struct tm today;
      localtime_r(&now, &today);
      year = today.tm_year + 1900;
      month = today.tm_mon + 1;
      day = today.tm_mday;
      if (year < MIN_YEAR) {
        error = "The date is unknown, enter it as well, e.g. 2026-11-20 14:30";
        return false;
      }
    } else if (!date_time) {
      error = "Expected e.g. 2026-11-20 14:30, 14:30 or @1795000000";
      return false;
    }

    local.tm_year = year - 1900;
    local.tm_mon = month - 1;
    local.tm_mday = day;
    local.tm_hour = hour;
    local.tm_min = minute;
    local.tm_sec = second;
    // Let the timezone decide about daylight saving time
    local.tm_isdst = -1;
    struct tm requested = local;
    utc = mktime(&local);
    // mktime normalizes invalid values, e.g. the 31st of February or a
    // time skipped by daylight saving time, which are rejected here
    if (utc == static_cast<time_t>(-1) || local.tm_year != requested.tm_year ||
        local.tm_mon != requested.tm_mon ||
        local.tm_mday != requested.tm_mday ||
        local.tm_hour != requested.tm_hour ||
        local.tm_min != requested.tm_min || local.tm_sec != requested.tm_sec) {
      error = "Not a valid local date and time";
      return false;
    }
  }

  struct tm check;
  gmtime_r(&utc, &check);
  int year = check.tm_year + 1900;
  if (year < MIN_YEAR || year > MAX_YEAR) {
    error = "The year needs to be between " + std::to_string(MIN_YEAR) +
            " and " + std::to_string(MAX_YEAR);
    return false;
  }
  return true;
}

/**
 * Function used to apply a changed timezone immediately
 */
void Clock::applyTimezone() {
  setenv("TZ", ntp_timezone.c_str(), 1);
  tzset();
}

const char* Clock::sourceName(Source source) {
  switch (source) {
    case Source::RTC:
      return "RTC";
    case Source::NTP:
      return "NTP";
    case Source::MANUAL:
      return "Manual";
    default:
      return "None";
  }
}

/**
 * Function used to check if the time is known, either from NTP, the RTC or
 * because it was set manually
 */
bool Clock::synced() const { return _source != Source::NONE; }

Source Clock::source() const { return _source; }

const std::string& Clock::syncServer() const { return _sync_server; }

bool Clock::syncServerFromDhcp() const { return _sync_server_dhcp; }

const std::string& Clock::dhcpServer() const { return _dhcp_server; }

/**
 * Function used to format the local time
 *
 * @param format Format as used by strftime, e.g. "%H:%M"
 */
String Clock::format(const char* format) const {
  time_t now = time(nullptr);
  struct tm local;
  localtime_r(&now, &local);
  char buffer[32];
  strftime(buffer, sizeof(buffer), format, &local);
  return String(buffer);
}

/**
 * Function used to format the local time as shown on the matrix, e.g.
 * "21:41" or "9:41 PM". The 12 hour format leaves out the leading zero of
 * the hour, like most clocks do.
 */
String Clock::formatTime() const {
  if (!twelve_hour) return format("%H:%M");
  String time = format(am_pm ? "%I:%M %p" : "%I:%M");
  if (time.startsWith("0")) time.remove(0, 1);
  return time;
}

}  // namespace application::clock
