// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_BT_AGENT_APP_HPP
#define LCOS_BT_AGENT_APP_HPP

#include "backends/bt_agent.hpp"

#include <gtkmm/dialog.h>

#include <map>
#include <memory>

namespace lcos {

// Dialogs for the pairing agent: PIN and passkey entry, yes/no questions
// (compare a code, allow a service, accept a file), and a code to type on
// the other device.
class GtkBtPrompter : public BtPrompter {
 public:
  ~GtkBtPrompter() override;
  void ask_pin(int id, const std::string& device, std::function<void(bool, std::string)> done) override;
  void ask_passkey(int id, const std::string& device, std::function<void(bool, unsigned)> done) override;
  void ask_yes_no(int id, const std::string& title, const std::string& question,
                  std::function<void(bool)> done) override;
  void ask_choice(int id, BtAskKind kind, const std::string& title, const std::string& question,
                  std::function<void(bool)> done) override;
  void ask_confirm_code(int id, const std::string& device, const std::string& code,
                        std::function<void(bool)> done) override;
  void show_code(int id, const std::string& device, const std::string& code) override;
  void close(int id) override;

  // For tests and screenshots.
  Gtk::Dialog* dialog(int id);

 private:
  void finish(int id);
  std::map<int, std::unique_ptr<Gtk::Dialog>> dialogs_;
  sigc::connection display_timer_;
};

// `lcos-settings --bt-agent`: one agent per session (a second start exits),
// no window, until the session ends.
int run_bluetooth_agent(int argc, char** argv);

}  // namespace lcos

#endif
