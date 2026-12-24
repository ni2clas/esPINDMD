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

#include "DhcpNtp.hpp"

#include <Arduino.h>
#include <lwip/pbuf.h>
#include <lwip/prot/dhcp.h>

namespace network::dhcp_ntp {

// The magic cookie precedes the options
constexpr uint16_t MAGIC_COOKIE_OFS = DHCP_OPTIONS_OFS - 4;

// Written by the network task, read by the system task
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static ip4_addr_t stored[MAX_SERVERS];
static size_t stored_count = 0;

size_t servers(ip4_addr_t out[MAX_SERVERS]) {
  portENTER_CRITICAL(&lock);
  size_t count = stored_count;
  for (size_t i = 0; i < count; i++) out[i] = stored[i];
  portEXIT_CRITICAL(&lock);
  return count;
}

/**
 * Function used to read the NTP servers of a received DHCP message. Only
 * an acknowledged lease is taken, the offers before it may come from other
 * DHCP servers.
 *
 * @param p The pbuf the hook got, the start of the message if it holds
 *          the magic cookie at its place
 */
static void readMessage(const struct pbuf* p) {
  if (!p || p->tot_len < DHCP_OPTIONS_OFS) return;
  if (pbuf_get_at(p, MAGIC_COOKIE_OFS) != 0x63 ||
      pbuf_get_at(p, MAGIC_COOKIE_OFS + 1) != 0x82 ||
      pbuf_get_at(p, MAGIC_COOKIE_OFS + 2) != 0x53 ||
      pbuf_get_at(p, MAGIC_COOKIE_OFS + 3) != 0x63) {
    return;
  }
  uint8_t message_type = 0;
  ip4_addr_t found[MAX_SERVERS];
  size_t count = 0;
  uint16_t index = DHCP_OPTIONS_OFS;
  while (index < p->tot_len) {
    uint8_t option = pbuf_get_at(p, index);
    if (option == DHCP_OPTION_END) break;
    if (option == DHCP_OPTION_PAD) {
      index++;
      continue;
    }
    if (index + 1 >= p->tot_len) break;
    uint8_t length = pbuf_get_at(p, index + 1);
    uint16_t value = index + 2;
    if (value + length > p->tot_len) break;
    if (option == DHCP_OPTION_MESSAGE_TYPE && length == 1) {
      message_type = pbuf_get_at(p, value);
    } else if (option == DHCP_OPTION_NTP && length % 4 == 0) {
      for (uint16_t i = 0; i < length && count < MAX_SERVERS; i += 4) {
        IP4_ADDR(&found[count], pbuf_get_at(p, value + i),
                 pbuf_get_at(p, value + i + 1), pbuf_get_at(p, value + i + 2),
                 pbuf_get_at(p, value + i + 3));
        count++;
      }
    }
    index = value + length;
  }
  if (message_type != DHCP_ACK) return;
  portENTER_CRITICAL(&lock);
  for (size_t i = 0; i < count; i++) stored[i] = found[i];
  stored_count = count;
  portEXIT_CRITICAL(&lock);
}

}  // namespace network::dhcp_ntp

// The hook of the Arduino libraries, see servers()
extern "C" void __real_dhcp_parse_extra_opts(struct dhcp* dhcp, uint8_t state,
                                             uint8_t option, uint8_t len,
                                             struct pbuf* p, uint16_t offset);

extern "C" void __wrap_dhcp_parse_extra_opts(struct dhcp* dhcp, uint8_t state,
                                             uint8_t option, uint8_t len,
                                             struct pbuf* p, uint16_t offset) {
  network::dhcp_ntp::readMessage(p);
  __real_dhcp_parse_extra_opts(dhcp, state, option, len, p, offset);
}
