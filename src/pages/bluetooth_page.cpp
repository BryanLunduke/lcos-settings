// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/bluetooth_page.hpp"
#include "i18n.hpp"

#include "logic/sample.hpp"
#include "ui_util.hpp"

#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <glibmm/spawn.h>
#include <gtkmm/filechooserdialog.h>
#include <gtkmm/image.h>
#include <gtkmm/scrolledwindow.h>

namespace lcos {
namespace {

std::string device_label(const BtDevice& device) { return device.name.empty() ? device.address : device.name; }

}  // namespace

BluetoothPage::BluetoothPage() : scan_(_("_Scan"), true) {
  begin_mnemonic_page();
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  auto* page = make_vbox(8);
  scroll->add(*page);
  pack_start(*scroll, Gtk::PACK_EXPAND_WIDGET);

  page->pack_start(*make_empty_state("bluetooth", "Looking for Bluetooth…", &status_), Gtk::PACK_SHRINK);
  page->set_margin_bottom(16);
  body_ = make_vbox(8);

  auto* adapter = make_vbox(8);
  FormGrid form;
  form.add(_("Powered"), powered_);
  form.add(_("Discoverable"), discoverable_);
  for (const auto& choice : discoverable_timeout_choices()) {
    timeout_.append(std::to_string(choice.first), choice.second);
  }
  form.add(_("Stay discoverable for"), timeout_);
  form.add(_("Name"), name_);
  adapter->pack_start(form.grid(), Gtk::PACK_SHRINK);
  name_note_ = make_note("");
  name_note_->set_no_show_all(true);
  adapter->pack_start(*name_note_, Gtk::PACK_SHRINK);
  agent_note_ = make_note(_("When you pair, or a device sends you a file, Command Center asks you first."));
  adapter->pack_start(*agent_note_, Gtk::PACK_SHRINK);
  body_->pack_start(*make_frame(_("Adapter"), *adapter), Gtk::PACK_SHRINK);

  // Each row carries its own Pair, Connect, or Disconnect, Send file, and
  // a "…" menu for Rename, Trusted, and Remove. Scan is the page's button.
  devices_.set_selection_mode(Gtk::SELECTION_NONE);
  set_accessible_name(devices_, "Bluetooth devices");
  auto* list_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  list_scroll->get_style_context()->add_class("lcos-list");
  list_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  list_scroll->set_shadow_type(Gtk::SHADOW_IN);

  list_scroll->add(devices_);
  auto* devices = make_vbox(8);
  devices->pack_start(*list_scroll, Gtk::PACK_SHRINK);
  auto* actions = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  actions->get_style_context()->add_class("lcos-actions");
  scan_.set_tooltip_text(_("Look for nearby devices for about 15 seconds"));
  actions->pack_start(scan_, Gtk::PACK_SHRINK);
  devices->pack_start(*actions, Gtk::PACK_SHRINK);
  // Progress and results get their own line, so the Downloads hint stays.
  transfer_note_ = make_note("");
  transfer_note_->set_no_show_all(true);
  devices->pack_start(*transfer_note_, Gtk::PACK_SHRINK);
  devices->pack_start(*make_note(_("Files sent to this computer are saved in Downloads after you accept them.")),
                      Gtk::PACK_SHRINK);
  body_->pack_start(*make_frame(_("Devices"), *devices), Gtk::PACK_SHRINK);
  page->pack_start(*body_, Gtk::PACK_SHRINK);

  // Bluetooth is a live page (CODE-REVIEW #31): every adapter change takes
  // effect at once and is not a pending change; Close just closes.
  powered_.property_active().signal_changed().connect([this] {
    if (freeze_ > 0 || !snapshot_.adapter) {
      return;
    }
    const std::string error = client_.set_powered(snapshot_.adapter_info.path, powered_.get_active());
    if (!error.empty()) {
      tell(error);
    }
    refresh();
  });
  timeout_.signal_changed().connect([this] {
    if (freeze_ > 0 || !snapshot_.adapter) {
      return;
    }
    unsigned seconds = 0;
    try {
      seconds = static_cast<unsigned>(std::stoul(std::string(timeout_.get_active_id())));
    } catch (const std::exception&) {
      return;
    }
    const std::string error = client_.set_discoverable_timeout(snapshot_.adapter_info.path, seconds);
    if (!error.empty()) {
      tell(error);
      refresh();
    }
  });
  discoverable_.property_active().signal_changed().connect([this] {
    if (freeze_ > 0 || !snapshot_.adapter) {
      return;
    }
    const std::string error =
        client_.set_discoverable(snapshot_.adapter_info.path, discoverable_.get_active());
    if (!error.empty()) {
      tell(error);
    }
    refresh();
  });
  name_.signal_activate().connect([this] { apply_name(); });
  name_.signal_focus_out_event().connect([this](GdkEventFocus*) {
    apply_name();
    return false;
  });
  scan_.signal_clicked().connect([this] {
    if (!snapshot_.adapter) {
      return;
    }
    const std::string error = client_.start_discovery(snapshot_.adapter_info.path);
    if (!error.empty()) {
      tell(error);
      return;
    }
    scans_left_ = 8;
    scan_.set_sensitive(false);
    if (!scan_timer_.connected()) {
      scan_timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &BluetoothPage::scan_tick), 2000);
    }
  });
  show_all();
  refresh();
  watch_bluez();
}

BluetoothPage::~BluetoothPage() {
  scan_timer_.disconnect();
  transfer_timer_.disconnect();
  soon_.disconnect();
  alive_.reset();
  if (watch_id_ != 0) {
    g_bus_unwatch_name(watch_id_);
  }
  if (bus_ != nullptr) {
    for (guint id : signal_ids_) {
      g_dbus_connection_signal_unsubscribe(bus_, id);
    }
    g_object_unref(bus_);
  }
  if (snapshot_.adapter && scans_left_ > 0) {
    client_.stop_discovery(snapshot_.adapter_info.path);
  }
}

void BluetoothPage::on_page_shown() {
  stale_ = false;
  refresh();
}

void BluetoothPage::tell(const std::string& message) { report_error(*this, "Bluetooth", message); }

// The adapter name is kept on Enter or when the field loses focus. An
// empty or invalid name puts the old one back, with a note, not a dialog.
void BluetoothPage::apply_name() {
  if (freeze_ > 0 || !snapshot_.adapter) {
    return;
  }
  const std::string text = name_.get_text();
  if (text == snapshot_.adapter_info.name) {
    return;
  }
  std::string error = text.find_first_not_of(" \t") == std::string::npos ? std::string("The adapter needs a name.")
                                                                         : bluetooth_alias_error(text);
  if (error.empty()) {
    error = client_.set_name(snapshot_.adapter_info.path, text);
  }
  if (!error.empty()) {
    Freeze freeze(freeze_);
    name_.set_text(snapshot_.adapter_info.name);
    name_note_->set_text(error + " The name stays “" + snapshot_.adapter_info.name + "”.");
    name_note_->show();
    return;
  }
  name_note_->hide();
  refresh();
}

// The page follows bluetoothd starting and stopping, adapters coming and
// going, and device changes, without a manual refresh (TEST-PASS H5).
void BluetoothPage::watch_bluez() {
  if (settings_sample()) {
    return;
  }
  using Watch = std::pair<BluetoothPage*, std::weak_ptr<bool>>;
  auto changed = [](GDBusConnection*, const gchar*, gpointer user) {
    auto* watch = static_cast<Watch*>(user);
    if (!watch->second.expired()) {
      watch->first->refresh_soon();
    }
  };
  watch_id_ = g_bus_watch_name(
      G_BUS_TYPE_SYSTEM, "org.bluez", G_BUS_NAME_WATCHER_FLAGS_NONE,
      [](GDBusConnection*, const gchar*, const gchar*, gpointer user) {
        auto* watch = static_cast<Watch*>(user);
        if (!watch->second.expired()) {
          watch->first->refresh_soon();
        }
      },
      changed, new Watch(this, alive_), [](gpointer user) { delete static_cast<Watch*>(user); });
  bus_ = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
  if (bus_ == nullptr) {
    return;
  }
  const char* members[] = {"InterfacesAdded", "InterfacesRemoved", "PropertiesChanged"};
  const char* interfaces[] = {"org.freedesktop.DBus.ObjectManager", "org.freedesktop.DBus.ObjectManager",
                              "org.freedesktop.DBus.Properties"};
  for (int index = 0; index < 3; ++index) {
    signal_ids_.push_back(g_dbus_connection_signal_subscribe(
        bus_, "org.bluez", interfaces[index], members[index], nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*, gpointer user) {
          auto* watch = static_cast<Watch*>(user);
          if (!watch->second.expired()) {
            watch->first->refresh_soon();
          }
        },
        new Watch(this, alive_), [](gpointer user) { delete static_cast<Watch*>(user); }));
  }
}

void BluetoothPage::refresh_soon() {
  if (soon_.connected()) {
    return;
  }
  soon_ = Glib::signal_timeout().connect(
      [this] {
        if (get_mapped()) {
          refresh();
        } else {
          stale_ = true;
        }
        return false;
      },
      300);
}

const BtDevice* BluetoothPage::find(const std::string& path) const {
  for (const auto& device : snapshot_.devices) {
    if (device.path == path) {
      return &device;
    }
  }
  return nullptr;
}

// Row buttons run after their click returns, because the action rebuilds
// the list and so destroys the row that was clicked.
void BluetoothPage::later(std::function<void()> action) {
  Glib::signal_idle().connect_once(sigc::track_obj(action, *this));
}

void BluetoothPage::pair_device(const std::string& path) {
  const BtDevice* device = find(path);
  if (device == nullptr || pairing_) {
    return;
  }
  // The agent shows the code dialogs. Pair is asynchronous so this window
  // keeps drawing while the person compares codes.
  ensure_agent();
  pairing_ = true;
  set_status("Pairing with " + device_label(*device) + "…");
  rebuild_devices();
  const std::weak_ptr<bool> alive = alive_;
  client_.pair_device_async(path, [this, alive, path](const std::string& error) {
    if (alive.expired()) {
      return;
    }
    pairing_ = false;
    if (error.empty()) {
      // A paired headset or phone should reconnect without asking again
      // (TEST-PASS M4): pairing from here marks the device Trusted.
      client_.set_trusted(path, true);
    }
    set_status(error.empty() ? "Paired." : error);
    if (!error.empty() && error != "Pairing was canceled.") {
      tell(error);
    }
    refresh();
  });
}

void BluetoothPage::connect_device(const std::string& path, bool on) {
  if (find(path) == nullptr || busy_.count(path) != 0) {
    return;
  }
  run_device(path, on ? "Connecting…" : "Disconnecting…", [this, path, on](BluezClient::Done done) {
    if (on) {
      client_.connect_device_async(path, std::move(done));
    } else {
      client_.disconnect_device_async(path, std::move(done));
    }
  });
}

// A slow device call: the row says what is happening and its buttons are
// off until BlueZ answers; the answer is dropped if the page is gone.
void BluetoothPage::run_device(const std::string& path, const std::string& note,
                               std::function<void(BluezClient::Done)> start) {
  busy_[path] = note;
  rebuild_devices();
  const std::weak_ptr<bool> alive = alive_;
  start([this, alive, path](const std::string& error) {
    if (alive.expired()) {
      return;
    }
    busy_.erase(path);
    if (!error.empty()) {
      tell(error);
    }
    refresh();
  });
}

void BluetoothPage::set_trust(const std::string& path, bool trusted) {
  const BtDevice* device = find(path);
  if (device == nullptr) {
    return;
  }
  const std::string error = client_.set_trusted(path, trusted);
  if (!error.empty()) {
    tell(error);
  }
  refresh();
}

void BluetoothPage::remove_device(const std::string& path) {
  const BtDevice* device = find(path);
  if (device == nullptr || !snapshot_.adapter) {
    return;
  }
  const std::string name = device_label(*device);
  if (!confirm_action(*this, "Remove " + name + "?", "This forgets the device.", "_Remove")) {
    return;
  }
  const std::string adapter = snapshot_.adapter_info.path;
  run_device(path, "Removing…", [this, adapter, path](BluezClient::Done done) {
    client_.remove_device_async(adapter, path, std::move(done));
  });
}

Gtk::ListBoxRow* BluetoothPage::device_row(const BtDevice& device) {
  auto* icon = Gtk::manage(new Gtk::Image());
  icon->set_from_icon_name(bluetooth_device_icon(device.icon), Gtk::ICON_SIZE_LARGE_TOOLBAR);
  const std::string name = device_label(device);
  const auto busy = busy_.find(device.path);
  const bool working = busy != busy_.end();
  RowParts parts = make_action_row(icon, name, bluetooth_pills(device),
                                   working ? busy->second : bluetooth_row_summary(device));
  parts.row->set_name(device.path);
  parts.row->set_tooltip_text(bluetooth_row_tooltip(device));
  const std::string path = device.path;
  const bool ready = snapshot_.adapter && snapshot_.adapter_info.powered && !working;
  Gtk::Button* main = nullptr;
  if (!device.paired) {
    main = make_row_button(_("Pair"), "Pair with " + name);
    main->set_sensitive(ready && !pairing_);
    main->signal_clicked().connect([this, path] { later([this, path] { pair_device(path); }); });
  } else if (device.connected) {
    main = make_row_button(_("Disconnect"), "Disconnect " + name);
    main->set_sensitive(ready);
    main->signal_clicked().connect([this, path] { later([this, path] { connect_device(path, false); }); });
  } else {
    main = make_row_button(_("Connect"), "Connect " + name);
    main->set_sensitive(ready);
    main->signal_clicked().connect([this, path] { later([this, path] { connect_device(path, true); }); });
  }
  parts.actions->pack_start(*main, Gtk::PACK_SHRINK);
  if (device.paired && bluetooth_offers_send(device)) {
    auto* send = make_row_button(_("Send file…"), "Send a file to " + name);
    send->set_sensitive(ready && transfer_.empty());
    send->signal_clicked().connect([this, path] { later([this, path] { send_file(path); }); });
    parts.actions->pack_start(*send, Gtk::PACK_SHRINK);
  }
  const bool trusted = device.trusted;
  std::vector<RowMenuItem> more;
  more.push_back({"Rename…", [this, path] { later([this, path] { rename_device(path); }); }});
  RowMenuItem trust{"Trusted", [this, path, trusted] { later([this, path, trusted] { set_trust(path, !trusted); }); }};
  trust.check = true;
  trust.active = trusted;
  more.push_back(trust);
  more.push_back({"Remove…", [this, path] { later([this, path] { remove_device(path); }); }});
  auto* menu = make_row_menu("More actions for " + name, more);
  menu->set_sensitive(snapshot_.adapter && !working);
  parts.actions->pack_start(*menu, Gtk::PACK_SHRINK);
  return parts.row;
}

bool BluetoothPage::scan_tick() {
  refresh();
  if (--scans_left_ <= 0) {
    if (snapshot_.adapter) {
      client_.stop_discovery(snapshot_.adapter_info.path);
    }
    scan_.set_sensitive(snapshot_.adapter);
    return false;
  }
  return true;
}

void BluetoothPage::refresh() {
  const bool sample = settings_sample();
  snapshot_ = client_.snapshot(sample);
  auto show_banner = [this](bool show) {
    if (auto* banner = status_->get_parent()) {
      if (show) {
        banner->show();
      } else {
        banner->hide();
      }
    }
  };
  if (!snapshot_.service) {
    busy_.clear();
    status_->set_text("Bluetooth is off or not available. Plug in an adapter or start the Bluetooth service; "
                      "this page updates by itself.");
    show_banner(true);
    body_->set_sensitive(false);
  } else if (!snapshot_.adapter) {
    status_->set_text(_("No Bluetooth adapter was found. Plug one in; this page updates by itself."));
    show_banner(true);
    body_->set_sensitive(false);
  } else {
    status_->set_text("");
    show_banner(false);
    body_->set_sensitive(true);
  }
  rebuild();
}

void BluetoothPage::rebuild() {
  Freeze freeze(freeze_);
  powered_.set_active(snapshot_.adapter_info.powered);
  discoverable_.set_active(snapshot_.adapter_info.discoverable);
  const std::string timeout = std::to_string(snapshot_.adapter_info.discoverable_timeout);
  if (!timeout_.set_active_id(timeout)) {
    timeout_.append(timeout, discoverable_timeout_label(snapshot_.adapter_info.discoverable_timeout));
    timeout_.set_active_id(timeout);
  }
  if (!name_.has_focus()) {
    name_.set_text(snapshot_.adapter_info.name);
  }
  scan_.set_sensitive(snapshot_.adapter && scans_left_ <= 0);
  rebuild_devices();
  if (!settings_sample()) {
    const bool running = bluetooth_agent_running();
    if (blueman_running()) {
      // CODE-REVIEW #29: Blueman's applet, if someone installed and
      // started it, takes pairing and incoming files instead.
      agent_note_->set_text(_("Blueman is running, so it asks about pairing and incoming files instead."));
    } else {
      agent_note_->set_text(running ? "When you pair, or a device sends you a file, Command Center asks you first."
                                    : "When you pair, Command Center starts its pairing helper.");
    }
    agent_note_->set_tooltip_text(running ? "The LCOS Bluetooth agent (lcos-settings --bt-agent) is running."
                                          : "The LCOS Bluetooth agent is not running yet.");
  }
}

void BluetoothPage::rebuild_devices() {
  Freeze freeze(freeze_);
  for (auto* child : devices_.get_children()) {
    devices_.remove(*child);
  }
  for (const auto& device : snapshot_.devices) {
    devices_.append(*device_row(device));
  }
  if (snapshot_.devices.empty()) {
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    row->set_selectable(false);
    auto* label = make_note(snapshot_.adapter ? "No devices yet. Scan to look for some."
                                              : "Devices appear when an adapter is available.");
    label->set_margin_top(8);
    label->set_margin_bottom(8);
    row->add(*label);
    devices_.append(*row);
  }
  devices_.show_all();
  fit_list_height(devices_, 240);
}

void BluetoothPage::sync_device_buttons() { rebuild_devices(); }

void BluetoothPage::ensure_agent() {
  if (settings_sample() || bluetooth_agent_running()) {
    return;
  }
  std::string program = "lcos-settings";
  if (gchar* self = g_file_read_link("/proc/self/exe", nullptr)) {
    program = self;
    g_free(self);
  }
  try {
    Glib::spawn_async("", std::vector<std::string>{program, "--bt-agent"}, Glib::SPAWN_DEFAULT);
  } catch (const Glib::Error& error) {
    tell(std::string("The Bluetooth agent did not start: ") + error.what());
  }
}

void BluetoothPage::rename_device(const std::string& path) {
  const BtDevice* device = find(path);
  if (device == nullptr) {
    return;
  }
  Gtk::Dialog dialog(_("Rename Device"), true);
  if (auto* parent = dynamic_cast<Gtk::Window*>(get_toplevel())) {
    dialog.set_transient_for(*parent);
  }
  prepare_dialog(dialog);
  dialog.set_resizable(false);
  dialog.set_default_size(380, -1);
  auto* label = make_label("Name for " + device_label(*device));
  label->get_style_context()->add_class("lcos-strong");
  label->set_line_wrap(true);
  label->set_max_width_chars(44);
  dialog.get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);
  Gtk::Entry entry;
  entry.set_text(device->name);
  entry.set_activates_default(true);
  entry.set_width_chars(32);
  entry.set_tooltip_text("Address " + device->address);
  set_accessible_name(entry, "Device name");
  dialog.get_content_area()->pack_start(entry, Gtk::PACK_SHRINK);
  auto* problem = make_note("");
  problem->set_name("lcos-rename-error");
  problem->set_line_wrap(true);
  problem->set_max_width_chars(44);
  problem->set_no_show_all(true);
  dialog.get_content_area()->pack_start(*problem, Gtk::PACK_SHRINK);
  dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
  dialog.add_button(_("Re_name"), Gtk::RESPONSE_OK);
  dialog.set_default_response(Gtk::RESPONSE_OK);
  dialog.show_all();
  // A name BlueZ would refuse keeps the dialog open with what was typed
  // (TEST-PASS M19).
  while (dialog.run() == Gtk::RESPONSE_OK) {
    const std::string error = client_.set_alias(path, entry.get_text());
    if (error.empty()) {
      dialog.hide();
      refresh();
      return;
    }
    problem->set_text(error);
    problem->show();
    entry.grab_focus();
  }
}

void BluetoothPage::send_file(const std::string& path) {
  const BtDevice* device = find(path);
  if (device == nullptr || !transfer_.empty()) {
    return;
  }
  const std::string address = device->address;
  const std::string name = device->name.empty() ? device->address : device->name;
  Gtk::FileChooserDialog chooser("Send a File to " + name, Gtk::FILE_CHOOSER_ACTION_OPEN);
  if (auto* parent = dynamic_cast<Gtk::Window*>(get_toplevel())) {
    chooser.set_transient_for(*parent);
  }
  chooser.set_default_size(720, 460);
  chooser.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
  chooser.add_button(_("_Send"), Gtk::RESPONSE_ACCEPT);
  if (chooser.run() != Gtk::RESPONSE_ACCEPT) {
    return;
  }
  const std::string file = chooser.get_filename();
  chooser.hide();
  transfer_ = "starting";
  transfer_name_ = Glib::path_get_basename(file);
  set_status("Connecting to " + name + "…");
  sync_device_buttons();
  const std::weak_ptr<bool> alive = alive_;
  client_.send_file_async(address, file,
                          [this, alive, name](const std::string& error, const std::string& transfer,
                                              const std::string& session) {
                            if (alive.expired()) {
                              return;
                            }
                            if (!error.empty()) {
                              transfer_.clear();
                              set_status("");
                              sync_device_buttons();
                              tell(error);
                              return;
                            }
                            transfer_ = transfer.empty() ? std::string("sample") : transfer;
                            transfer_session_ = session;
                            transfer_stalled_ = 0;
                            transfer_sent_ = 0;
                            transfer_size_ = 0;
                            set_status("Sending " + transfer_name_ + " to " + name + "…");
                            transfer_timer_ = Glib::signal_timeout().connect(
                                sigc::mem_fun(*this, &BluetoothPage::transfer_tick), 500);
                          });
}

// Polls without blocking. It stops when obexd says complete or error, or
// drops the transfer; a stall cap (no bytes for 2 minutes) replaces the old
// 10-minute wall clock, so large files finish (CODE-REVIEW #10).
bool BluetoothPage::transfer_tick() {
  if (transfer_polling_) {
    return true;
  }
  transfer_polling_ = true;
  const std::weak_ptr<bool> alive = alive_;
  client_.transfer_status_async(transfer_, [this, alive](const std::string& status, unsigned long long sent,
                                                         unsigned long long size) {
    if (alive.expired()) {
      return;
    }
    transfer_polling_ = false;
    if (transfer_.empty()) {
      return;
    }
    if (status == "gone") {
      sent = transfer_sent_;
      size = transfer_size_;
    }
    if (sent > transfer_sent_ || status == "queued") {
      transfer_stalled_ = 0;
    } else {
      ++transfer_stalled_;
    }
    transfer_sent_ = std::max(transfer_sent_, sent);
    if (size > 0) {
      transfer_size_ = size;
    }
    const bool stalled = transfer_stalled_ > kTransferStallPolls;
    const bool done = status == "complete" || status == "error" || status == "gone" || stalled;
    if (!done) {
      if (transfer_size_ > 0) {
        set_status("Sending " + transfer_name_ + "… " + std::to_string(transfer_sent_ * 100 / transfer_size_) + "%");
      }
      return;
    }
    const bool all_sent =
        status == "complete" || (status == "gone" && transfer_size_ > 0 && transfer_sent_ >= transfer_size_);
    set_status(all_sent ? "Sent " + transfer_name_ + "."
               : status == "gone" ? "The transfer of " + transfer_name_ + " ended. Check the other device."
               : stalled           ? "Sending " + transfer_name_ + " stopped making progress."
                                   : "Sending " + transfer_name_ + " did not finish.");
    client_.end_session(transfer_session_);
    transfer_.clear();
    transfer_session_.clear();
    transfer_timer_.disconnect();
    sync_device_buttons();
  });
  return true;
}

void BluetoothPage::set_status(const std::string& text) {
  transfer_note_->set_text(text);
  transfer_note_->set_visible(!text.empty());
}

bool BluetoothPage::blueman_running() const {
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (bus == nullptr) {
    return false;
  }
  GVariant* reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                "org.freedesktop.DBus", "NameHasOwner",
                                                g_variant_new("(s)", "org.blueman.Applet"), G_VARIANT_TYPE("(b)"),
                                                G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
  g_object_unref(bus);
  gboolean owned = FALSE;
  if (reply != nullptr) {
    g_variant_get(reply, "(b)", &owned);
    g_variant_unref(reply);
  }
  return owned != FALSE;
}

}  // namespace lcos
