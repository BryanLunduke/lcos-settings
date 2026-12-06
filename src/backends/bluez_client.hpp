// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_BLUEZ_CLIENT_HPP
#define LCOS_BLUEZ_CLIENT_HPP

#include "logic/bluetooth_model.hpp"

#include <functional>
#include <string>

namespace lcos {

// BlueZ over the system D-Bus. A missing service or adapter is a snapshot flag.
class BluezClient {
 public:
  using Done = std::function<void(const std::string&)>;
  using SendDone = std::function<void(const std::string& error, const std::string& transfer,
                                      const std::string& session)>;
  using StatusDone = std::function<void(const std::string& status, unsigned long long sent,
                                        unsigned long long size)>;

  BtSnapshot snapshot(bool sample) const;
  std::string set_powered(const std::string& adapter, bool on);
  std::string set_discoverable(const std::string& adapter, bool on);
  std::string set_name(const std::string& adapter, const std::string& name);
  std::string start_discovery(const std::string& adapter);
  std::string stop_discovery(const std::string& adapter);
  std::string pair_device(const std::string& device);
  std::string connect_device(const std::string& device);
  std::string disconnect_device(const std::string& device);
  std::string set_trusted(const std::string& device, bool trusted);
  std::string remove_device(const std::string& adapter, const std::string& device);

  std::string set_alias(const std::string& device, const std::string& alias);
  std::string set_discoverable_timeout(const std::string& adapter, unsigned seconds);
  // Pair without blocking the main loop, so a pairing agent in this or
  // another process can show its dialog. done gets "" or the error.
  void pair_device_async(const std::string& device, std::function<void(const std::string&)> done);

  // OBEX Object Push through obexd on the session bus. *transfer gets the
  // org.bluez.obex.Transfer1 path to watch with transfer_status().
  std::string send_file(const std::string& address, const std::string& file, std::string* transfer,
                        std::string* session);
  // queued, active, suspended, complete, error; *sent and *size in bytes.
  std::string transfer_status(const std::string& transfer, unsigned long long* sent,
                              unsigned long long* size) const;
  void end_session(const std::string& session);

  // The slow calls without blocking the window (CODE-REVIEW #3). done runs
  // on the main loop with "" or a plain sentence; callers guard lifetime.
  void connect_device_async(const std::string& device, Done done);
  void disconnect_device_async(const std::string& device, Done done);
  void remove_device_async(const std::string& adapter, const std::string& device, Done done);
  void send_file_async(const std::string& address, const std::string& file, SendDone done);
  void transfer_status_async(const std::string& transfer, StatusDone done);
};

// True when the Command Center pairing agent owns its name on the session bus.
bool bluetooth_agent_running();

}  // namespace lcos

#endif
