// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_NM_BUILD_HPP
#define LCOS_NM_BUILD_HPP

#include "logic/network_model.hpp"

#include <NetworkManager.h>

#include <string>

namespace lcos {

// A new NMConnection for a Wi-Fi or wired draft, with a fresh UUID. Null and
// *error set when libnm rejects it (a missing certificate file, a bad key).
// The connection passes nm_connection_verify before it is returned.
NMConnection* build_connection(const ConnectionDraft& draft, std::string* error);

// Replaces ipv4 and ipv6 on an existing connection. False and *error when an
// address is rejected.
bool apply_ip_settings(NMConnection* connection, const Ipv4Edit& ipv4, const Ipv6Edit& ipv6,
                       std::string* error);

// Fills ssid, key_mgmt, ipv4 and ipv6 fields of info from a connection.
void read_connection_details(NMConnection* connection, NetConnection& info);

}  // namespace lcos

#endif
