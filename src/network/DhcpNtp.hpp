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

#include <lwip/ip4_addr.h>

#include <cstddef>

namespace network::dhcp_ntp {

// NTP servers kept from DHCP. SNTP has three slots, the third is kept for
// the configured fallback.
constexpr size_t MAX_SERVERS = 2;

/**
 * All NTP servers of the DHCP lease (option 42). The DHCP client of the
 * Arduino libraries keeps only the first one, so the lease is read here as
 * well: the client passes the options it doesn't handle itself to a hook,
 * together with the received message, which is wrapped by the linker
 * (-Wl,--wrap=dhcp_parse_extra_opts) to read option 42 from it. The hook is
 * only called if the lease contains such an option, which is the case for
 * the broadcast address the client always requests, so leases without it
 * only provide the first server.
 *
 * @param servers Receives up to MAX_SERVERS servers in the offered order
 * @return the number of servers, 0 before the first lease
 */
size_t servers(ip4_addr_t servers[MAX_SERVERS]);

}  // namespace network::dhcp_ntp
