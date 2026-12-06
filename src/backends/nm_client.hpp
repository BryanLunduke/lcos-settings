// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_NM_CLIENT_HPP
#define LCOS_NM_CLIENT_HPP

#include "logic/network_model.hpp"

#include <functional>
#include <functional>
#include <string>

namespace lcos {

// How a NetworkManager request ended. timed_out means we stopped waiting
// (NetworkManager may still finish it); error then holds a plain sentence.
struct NmResult {
  std::string error;
  bool timed_out = false;
};

// NetworkManager via libnm. Does not edit resolv.conf or install resolvconf.
class NmClient {
 public:
  using Done = std::function<void(const NmResult&)>;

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

  // The same requests without blocking. done always runs exactly once, on
  // the main loop, after the call returns: with the reply, an error, or a
  // timeout (the request is then cancelled; a late reply is dropped
  // safely). The window keeps painting; callers guard their own lifetime.
  void activate_async(const std::string& uuid, const std::string& device_path, const std::string& ap_path,
                      Done done);
  void disconnect_async(const std::string& uuid, Done done);
  void connect_wifi_async(const WifiNetwork& network, const ConnectionDraft& draft, Done done);
  void add_async(const ConnectionDraft& draft, Done done, std::string* uuid = nullptr);
  void import_vpn_async(const VpnFile& file, const std::string& name, Done done);

  // Starts the app's one shared NMClient without blocking; ready runs on
  // the main loop once it exists (or failed to). Calls made before then
  // open a short-lived client of their own.
  static void prepare_shared(std::function<void()> ready);
  static bool shared_is_ready();

  // How long to wait for NetworkManager before giving up (default 25 s).
  static void set_reply_timeout_ms(int ms);
};

}  // namespace lcos

#endif
