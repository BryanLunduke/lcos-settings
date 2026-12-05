// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_BT_AGENT_HPP
#define LCOS_BT_AGENT_HPP

#include <gio/gio.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

namespace lcos {

// What the agent asks the person. Every ask_* calls done exactly once,
// unless close() is called first. The GTK version shows dialogs; tests
// answer at once.
class BtPrompter {
 public:
  virtual ~BtPrompter() = default;
  virtual void ask_pin(int id, const std::string& device, std::function<void(bool, std::string)> done) = 0;
  virtual void ask_passkey(int id, const std::string& device, std::function<void(bool, unsigned)> done) = 0;
  // RequestConfirmation, RequestAuthorization, AuthorizeService, AuthorizePush.
  virtual void ask_yes_no(int id, const std::string& title, const std::string& question,
                          std::function<void(bool)> done) = 0;
  // RequestConfirmation: the same yes/no question, with the code given on
  // its own so the GTK prompt can show it in large type. The default asks
  // the plain question, so test prompters need not override it.
  virtual void ask_confirm_code(int id, const std::string& device, const std::string& code,
                                std::function<void(bool)> done) {
    ask_yes_no(id, "Pair with " + device + "?", "Does " + device + " show the code " + code + "?", std::move(done));
  }
  // DisplayPinCode and DisplayPasskey: shown until Cancel or the pairing ends.
  virtual void show_code(int id, const std::string& device, const std::string& code) = 0;
  // Closes the prompt for id without calling its done (BlueZ canceled it).
  virtual void close(int id) = 0;
};

// The Command Center pairing agent. On the system bus it exports
// org.bluez.Agent1 at kAgentPath, registers it with capability
// "KeyboardDisplay", and asks to be the default agent, again whenever
// bluetoothd restarts. On the session bus it exports org.bluez.obex.Agent1
// at kObexAgentPath and registers with obexd so incoming files are offered
// to the person and saved in receive_dir.
class BluetoothAgent {
 public:
  static constexpr const char* kAgentPath = "/org/lunduke/LcosSettings/BluetoothAgent";
  static constexpr const char* kObexAgentPath = "/org/lunduke/LcosSettings/ObexAgent";
  static constexpr const char* kCapability = "KeyboardDisplay";

  BluetoothAgent(std::unique_ptr<BtPrompter> prompter, std::string receive_dir);
  ~BluetoothAgent();
  BluetoothAgent(const BluetoothAgent&) = delete;
  BluetoothAgent& operator=(const BluetoothAgent&) = delete;

  // Exports the objects and starts watching org.bluez and org.bluez.obex.
  // False and *error when a bus is missing.
  bool start(std::string* error);
  bool registered() const { return registered_; }
  bool obex_registered() const { return obex_registered_; }
  int pending() const { return static_cast<int>(pending_.size()); }
  const std::string& last_error() const { return last_error_; }

  // D-Bus entry points (public for the GDBus vtable trampolines).
  void handle_agent(GDBusMethodInvocation* invocation, const char* method, GVariant* params);
  void handle_obex(GDBusMethodInvocation* invocation, const char* method, GVariant* params);
  void bluez_appeared();
  void bluez_vanished();
  void obex_appeared();
  void obex_vanished();

 private:
  int remember(GDBusMethodInvocation* invocation);
  GDBusMethodInvocation* take(int id);
  void cancel_all(const char* error_name);
  std::string device_name(const std::string& path);
  void register_agent();
  void register_obex();

  std::unique_ptr<BtPrompter> prompter_;
  std::string receive_dir_;
  GDBusConnection* system_ = nullptr;
  GDBusConnection* session_ = nullptr;
  guint agent_id_ = 0;
  guint obex_id_ = 0;
  guint bluez_watch_ = 0;
  guint obex_watch_ = 0;
  bool registered_ = false;
  bool obex_registered_ = false;
  int next_id_ = 1;
  std::map<int, GDBusMethodInvocation*> pending_;
  std::string last_error_;
  std::shared_ptr<bool> alive_;
};

}  // namespace lcos

#endif
