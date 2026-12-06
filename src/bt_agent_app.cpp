// SPDX-License-Identifier: GPL-3.0-or-later

#include "bt_agent_app.hpp"

#include "i18n.hpp"

#include "logic/bluetooth_model.hpp"
#include "logic/ui_copy.hpp"
#include "ui_util.hpp"

#include <glibmm/main.h>
#include <gtkmm/application.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/stylecontext.h>
#include <gtkmm/entry.h>
#include <gtkmm/image.h>
#include <gtkmm/messagedialog.h>

#include <iostream>

namespace lcos {
namespace {

constexpr int kDisplayId = 0;
constexpr int kAcceptDelayMs = 1000;

// Prompts sit above other windows but do not take the keyboard: what
// someone is typing elsewhere never lands in them (CODE-REVIEW #4). They
// are small fixed dialogs (no maximize) with the Bluetooth icon.
void place(Gtk::Dialog& dialog) {
  dialog.set_keep_above(true);
  dialog.set_position(Gtk::WIN_POS_CENTER);
  dialog.set_urgency_hint(true);
  dialog.set_focus_on_map(false);
  dialog.set_type_hint(Gdk::WINDOW_TYPE_HINT_DIALOG);
  dialog.set_resizable(false);
  dialog.set_icon_name("bluetooth");
}

// Reject/Cancel is the default and has the focus; the accepting button is
// off for a second after the prompt appears, so an Enter or click meant
// for something else cannot accept it.
void guard_accept(Gtk::Dialog& dialog, int refuse) {
  dialog.set_default_response(refuse);
  Gtk::Widget* accept = dialog.get_widget_for_response(Gtk::RESPONSE_OK);
  if (Gtk::Widget* no = dialog.get_widget_for_response(refuse)) {
    no->set_can_default(true);
    no->grab_default();
    no->grab_focus();
  }
  if (accept == nullptr) {
    return;
  }
  accept->set_sensitive(false);
  Glib::signal_timeout().connect_once(sigc::track_obj([accept] { accept->set_sensitive(true); }, *accept),
                                      kAcceptDelayMs);
}

// The Bluetooth icon, a short heading, and the question, shared by every
// pairing prompt.
Gtk::Box* prompt_head(const std::string& heading, const std::string& text, Gtk::Box** column_out) {
  auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 14));
  auto* icon = Gtk::manage(new Gtk::Image());
  icon->set_pixel_size(48);
  if (auto pixbuf = load_legacy_pixbuf("bluetooth", 48)) {
    icon->set(pixbuf);
  } else {
    icon->set_from_icon_name("bluetooth", Gtk::ICON_SIZE_DIALOG);
  }
  icon->set_valign(Gtk::ALIGN_START);
  row->pack_start(*icon, Gtk::PACK_SHRINK);
  auto* column = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  auto* title = make_label(heading);
  title->get_style_context()->add_class("lcos-dialog-title");
  title->set_line_wrap(true);
  // Long device names without spaces wrap too (TEST-PASS M20).
  title->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  title->set_max_width_chars(36);
  column->pack_start(*title, Gtk::PACK_SHRINK);
  auto* label = make_label(text);
  label->set_name("lcos-prompt-text");
  label->set_line_wrap(true);
  label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  // A floor on the width keeps the dialog from sizing itself for a
  // one-word-per-line wrap.
  label->set_width_chars(34);
  label->set_max_width_chars(40);
  column->pack_start(*label, Gtk::PACK_SHRINK);
  row->pack_start(*column, Gtk::PACK_EXPAND_WIDGET);
  if (column_out != nullptr) {
    *column_out = column;
  }
  return row;
}

// The code in large type, like the version on Overview: "004 821".
Gtk::Label* code_label(const std::string& code) {
  auto* label = make_label(bluetooth_code_display(code));
  label->set_name("lcos-pair-code");
  label->get_style_context()->add_class("lcos-code");
  label->set_selectable(true);
  label->set_margin_top(4);
  set_accessible_name(*label, "Pairing code " + code);
  return label;
}

Gtk::Dialog* entry_dialog(const std::string& heading, const std::string& text, Gtk::Entry** entry_out) {
  auto* dialog = new Gtk::Dialog("Bluetooth", false);
  place(*dialog);
  prepare_dialog(*dialog);
  Gtk::Box* column = nullptr;
  dialog->get_content_area()->pack_start(*prompt_head(heading, text, &column), Gtk::PACK_SHRINK);
  auto* entry = Gtk::manage(new Gtk::Entry());
  set_accessible_name(*entry, heading);
  column->pack_start(*entry, Gtk::PACK_SHRINK);
  dialog->add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
  dialog->add_button(_("_Pair"), Gtk::RESPONSE_OK);
  dialog->show_all();
  guard_accept(*dialog, Gtk::RESPONSE_CANCEL);
  // Enter in the field pairs only once something was typed into it.
  entry->signal_activate().connect([dialog, entry] {
    Gtk::Widget* pair = dialog->get_widget_for_response(Gtk::RESPONSE_OK);
    if (!entry->get_text().empty() && pair != nullptr && pair->get_sensitive()) {
      dialog->response(Gtk::RESPONSE_OK);
    }
  });
  *entry_out = entry;
  return dialog;
}

Gtk::Label* find_named_label(Gtk::Widget& widget, const char* name) {
  if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
    if (label->get_name() == name) {
      return label;
    }
  }
  Gtk::Label* found = nullptr;
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    container->foreach([&](Gtk::Widget& child) {
      if (found == nullptr) {
        found = find_named_label(child, name);
      }
    });
  }
  return found;
}

// The agent runs without the main window, so it carries the two rules its
// prompts use: the heading and the code in large type.
void install_prompt_css() {
  auto screen = Gdk::Screen::get_default();
  if (!screen) {
    return;
  }
  auto css = Gtk::CssProvider::create();
  css->load_from_data(
      ".lcos-dialog-title { font-size: 15px; font-weight: 700; color: @theme_fg_color; }"
      "label.lcos-code { font-size: 26px; font-weight: 700; letter-spacing: 2px; color: @theme_fg_color; }");
  Gtk::StyleContext::add_provider_for_screen(screen, css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

}  // namespace

GtkBtPrompter::~GtkBtPrompter() {
  display_timer_.disconnect();
  dialogs_.clear();
}

Gtk::Dialog* GtkBtPrompter::dialog(int id) {
  auto found = dialogs_.find(id);
  return found == dialogs_.end() ? nullptr : found->second.get();
}

void GtkBtPrompter::finish(int id) {
  if (id == kDisplayId) {
    display_timer_.disconnect();
  }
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
  Gtk::Dialog* dialog = entry_dialog("Pair with " + device,
                                     "Enter the PIN for " + device + ". Many devices use 0000 or 1234.", &entry);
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
  Gtk::Dialog* dialog =
      entry_dialog("Pair with " + device, "Enter the 6-digit passkey shown on " + device + ".", &entry);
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
  ask_choice(id, BtAskKind::Service, title, question, std::move(done));
}

void GtkBtPrompter::ask_choice(int id, BtAskKind kind, const std::string& title, const std::string& question,
                               std::function<void(bool)> done) {
  auto* dialog = new Gtk::Dialog("Bluetooth", false);
  place(*dialog);
  prepare_dialog(*dialog);
  dialog->get_content_area()->pack_start(*prompt_head(title, question, nullptr), Gtk::PACK_SHRINK);
  const char* no = kind == BtAskKind::Push ? _("_Decline") : _("_Reject");
  const char* yes = kind == BtAskKind::Push ? _("_Accept") : kind == BtAskKind::Pair ? _("_Pair") : _("_Allow");
  dialog->add_button(no, Gtk::RESPONSE_CANCEL);
  dialog->add_button(yes, Gtk::RESPONSE_OK);
  dialog->signal_response().connect([this, id, done](int response) {
    finish(id);
    done(response == Gtk::RESPONSE_OK);
  });
  dialog->show_all();
  guard_accept(*dialog, Gtk::RESPONSE_CANCEL);
  dialogs_[id].reset(dialog);
}

void GtkBtPrompter::ask_confirm_code(int id, const std::string& device, const std::string& code,
                                     std::function<void(bool)> done) {
  auto* dialog = new Gtk::Dialog("Bluetooth", false);
  place(*dialog);
  prepare_dialog(*dialog);
  Gtk::Box* column = nullptr;
  dialog->get_content_area()->pack_start(
      *prompt_head("Pair with " + device + "?", "Confirm that this code is on " + device + ".", &column),
      Gtk::PACK_SHRINK);
  column->pack_start(*code_label(code), Gtk::PACK_SHRINK);
  dialog->add_button(_("_Reject"), Gtk::RESPONSE_CANCEL);
  dialog->add_button(_("_Pair"), Gtk::RESPONSE_OK);
  dialog->signal_response().connect([this, id, done](int response) {
    finish(id);
    done(response == Gtk::RESPONSE_OK);
  });
  dialog->show_all();
  guard_accept(*dialog, Gtk::RESPONSE_CANCEL);
  dialogs_[id].reset(dialog);
}

void GtkBtPrompter::show_code(int, const std::string& device, const std::string& code) {
  const std::string text = "Type this code on " + device + ", then press Enter there.";
  if (Gtk::Dialog* existing = dialog(kDisplayId)) {
    Gtk::Label* shown = find_named_label(*existing, "lcos-pair-code");
    Gtk::Label* line = find_named_label(*existing, "lcos-prompt-text");
    if (shown != nullptr && line != nullptr) {
      shown->set_text(bluetooth_code_display(code));
      line->set_text(text);
      return;
    }
  }
  auto* dialog = new Gtk::Dialog("Bluetooth", false);
  place(*dialog);
  prepare_dialog(*dialog);
  Gtk::Box* column = nullptr;
  dialog->get_content_area()->pack_start(*prompt_head("Pairing with " + device, text, &column), Gtk::PACK_SHRINK);
  column->pack_start(*code_label(code), Gtk::PACK_SHRINK);
  dialog->add_button("_Close", Gtk::RESPONSE_CLOSE);
  dialog->signal_response().connect([this](int) { finish(kDisplayId); });
  dialog->show_all();
  dialogs_[kDisplayId].reset(dialog);
  // One timer per code window; a newer window replaces the old timer, so
  // an earlier pairing never closes it early (CODE-REVIEW #17).
  display_timer_.disconnect();
  display_timer_ = Glib::signal_timeout().connect_seconds([this] {
    finish(kDisplayId);
    return false;
  }, 90);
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
  // The prompts read "Bluetooth" in the taskbar, not "Lcos-settings".
  g_set_prgname("lcos-bluetooth");
  g_set_application_name(_("Bluetooth"));
  Gtk::Window::set_default_icon_name("bluetooth");
  auto app = Gtk::Application::create(app_argc, app_args, "org.lunduke.LcosSettings.BluetoothAgent",
                                      Gio::APPLICATION_FLAGS_NONE);
  std::unique_ptr<BluetoothAgent> agent;
  app->signal_activate().connect([&] {
    if (agent) {
      return;
    }
    install_prompt_css();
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
