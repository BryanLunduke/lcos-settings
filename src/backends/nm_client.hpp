// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_NM_CLIENT_HPP
#define LCOS_NM_CLIENT_HPP

#include "logic/network_model.hpp"

#include <string>

namespace lcos {

// NetworkManager via libnm. Does not edit resolv.conf or install resolvconf.
class NmClient {
 public:
  NetSnapshot snapshot(bool sample) const;
  std::string save(const NetConnection& edited, const std::string& password, bool set_password);
  std::string forget(const std::string& uuid);
  std::string wifi_password(const std::string& uuid, std::string& password) const;
  std::string import_vpn(const VpnFile& file, const std::string& name);

  // Asks every Wi-Fi device to scan. The list updates on the next snapshot.
  std::string request_scan();
  // Brings up a saved connection. device_path and ap_path may be empty.
  std::string activate(const std::string& uuid, const std::string& device_path = {},
                       const std::string& ap_path = {});
  // Takes down every active instance of a saved connection.
  std::string disconnect(const std::string& uuid);
  // Saves a new Wi-Fi network from the draft and joins it. A visible network
  // uses its access point; a hidden one is saved first and then activated.
  std::string connect_wifi(const WifiNetwork& network, const ConnectionDraft& draft);
  // Saves a new connection without bringing it up. *uuid gets its UUID.
  std::string add(const ConnectionDraft& draft, std::string* uuid = nullptr);
};

}  // namespace lcos

#endif
