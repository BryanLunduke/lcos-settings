// SPDX-License-Identifier: GPL-3.0-or-later

#include "bt_agent_app.hpp"

#include "logic/bluetooth_model.hpp"
#include "ui_util.hpp"

#include <glibmm/main.h>
#include <gtkmm/application.h>
#include <gtkmm/entry.h>
#include <gtkmm/messagedialog.h>

#include <iostream>

namespace lcos {
namespace {

constexpr int kDisplayId = 0;

void place(Gtk::Dialog& dialog) {
  dialog.set_keep_above(true);
  dialog.set_position(Gtk::WIN_POS_CENTER);
  dialog.set_urgency_hint(true);
  dialog.set_icon_name("bluetooth");
}

Gtk::Dialog* entry_dialog(const std::string& title, const std::string& text, Gtk::Entry** entry_out) {
  auto* dialog = new Gtk::Dialog(title, false);
  place(*dialog);
  prepare_dialog(*dialog);
  auto* label = make_label(text);
  label->set_line_wrap(true);
  label->set_max_width_chars(44);
  dialog->get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);
  auto* entry = Gtk::manage(new Gtk::Entry());
  entry->set_activates_default(true);
  set_accessible_name(*entry, title);
  dialog->get_content_area()->pack_start(*entry, Gtk::PACK_SHRINK);
  dialog->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
  dialog->add_button("_Pair", Gtk::RESPONSE_OK);
  dialog->set_default_response(Gtk::RESPONSE_OK);
  dialog->show_all();
  *entry_out = entry;
  return dialog;
}

}  // namespace

GtkBtPrompter::~GtkBtPrompter() { dialogs_.clear(); }

Gtk::Dialog* GtkBtPrompter::dialog(int id) {
  auto found = dialogs_.find(id);
  return found == dialogs_.end() ? nullptr : found->second.get();
}

void GtkBtPrompter::finish(int id) {
  // Never delete a dialog inside its own signal handler.
  auto found = dialogs_.find(id);
  if (found == dialogs_.end()) {
    return;
  }
  found->second->hide();
  std::shared_ptr<Gtk::Dialog> doomed(found->second.release());
  dialogs_.erase(found);
  Glib::signal_idle().connect_once([doomed] {});
}

void GtkBtPrompter::ask_pin(int id, const std::string& device, std::function<void(bool, std::string)> done) {
  Gtk::Entry* entry = nullptr;
  Gtk::Dialog* dialog =
      entry_dialog("Bluetooth PIN", "Enter the PIN for " + device + ". Many devices use 0000 or 1234.", &entry);
  entry->set_max_length(16);
  dialog->signal_response().connect([this, id, entry, done](int response) {
    const std::string pin = entry->get_text();
    finish(id);
    done(response == Gtk::RESPONSE_OK, pin);
  });
  dialogs_[id].reset(dialog);
}

void GtkBtPrompter::ask_passkey(int id, const std::string& device, std::function<void(bool, unsigned)> done) {
  Gtk::Entry* entry = nullptr;
  Gtk::Dialog* dialog = entry_dialog("Bluetooth Passkey", "Enter the 6-digit passkey shown on " + device + ".", &entry);
  entry->set_max_length(6);
  entry->set_input_purpose(Gtk::INPUT_PURPOSE_DIGITS);
  dialog->signal_response().connect([this, id, entry, done](int response) {
    unsigned passkey = 0;
    const bool ok = response == Gtk::RESPONSE_OK && bluetooth_passkey_parse(entry->get_text(), passkey);
    finish(id);
    done(ok, passkey);
  });
  dialogs_[id].reset(dialog);
}

void GtkBtPrompter::ask_yes_no(int id, const std::string& title, const std::string& question,
                               std::function<void(bool)> done) {
  auto* dialog = new Gtk::MessageDialog(title, false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, false);
  place(*dialog);
  dialog->set_title("Bluetooth");
  dialog->set_secondary_text(question);
  const bool file = title.find("file") != std::string::npos;
  dialog->add_button(file ? "_Decline" : "_Reject", Gtk::RESPONSE_CANCEL);
  dialog->add_button(file ? "_Accept" : (title.rfind("Pair", 0) == 0 ? "_Pair" : "_Allow"), Gtk::RESPONSE_OK);
  dialog->set_default_response(Gtk::RESPONSE_OK);
  dialog->signal_response().connect([this, id, done](int response) {
    finish(id);
    done(response == Gtk::RESPONSE_OK);
  });
  dialog->show_all();
  dialogs_[id].reset(dialog);
}

void GtkBtPrompter::show_code(int, const std::string& device, const std::string& code) {
  if (Gtk::Dialog* existing = dialog(kDisplayId)) {
    if (auto* message = dynamic_cast<Gtk::MessageDialog*>(existing)) {
      message->set_secondary_text("Type " + code + " on " + device + ", then press Enter there.");
      return;
    }
  }
  auto* dialog = new Gtk::MessageDialog("Pairing with " + device, false, Gtk::MESSAGE_INFO, Gtk::BUTTONS_NONE, false);
  place(*dialog);
  dialog->set_title("Bluetooth");
  dialog->set_secondary_text("Type " + code + " on " + device + ", then press Enter there.");
  dialog->add_button("_Close", Gtk::RESPONSE_CLOSE);
  dialog->signal_response().connect([this](int) { finish(kDisplayId); });
  dialog->show_all();
  dialogs_[kDisplayId].reset(dialog);
  Glib::signal_timeout().connect_seconds_once([this] { finish(kDisplayId); }, 90);
}

void GtkBtPrompter::close(int id) {
  finish(id);
  finish(kDisplayId);
}

int run_bluetooth_agent(int argc, char** argv) {
  (void)argc;
  int app_argc = 1;
  char* app_argv[] = {argv[0], nullptr};
  char** app_args = app_argv;
  auto app = Gtk::Application::create(app_argc, app_args, "org.lunduke.LcosSettings.BluetoothAgent",
                                      Gio::APPLICATION_FLAGS_NONE);
  std::unique_ptr<BluetoothAgent> agent;
  app->signal_activate().connect([&] {
    if (agent) {
      return;
    }
    const char* downloads = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    std::string receive = downloads != nullptr ? downloads : std::string(g_get_home_dir()) + "/Downloads";
    agent = std::make_unique<BluetoothAgent>(std::make_unique<GtkBtPrompter>(), receive);
    std::string error;
    if (!agent->start(&error)) {
      std::cerr << "lcos-settings --bt-agent: " << error << "\n";
      agent.reset();
      return;
    }
    app->hold();
  });
  return app->run(app_argc, app_args);
}

}  // namespace lcos
