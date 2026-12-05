// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/bluetooth_page.hpp"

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

Gtk::ListBoxRow* device_row(const BtDevice& device) {
  auto* row = Gtk::manage(new Gtk::ListBoxRow());
  auto* line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  line->set_margin_top(4);
  line->set_margin_bottom(4);
  line->set_margin_start(8);
  line->set_margin_end(8);
  auto* icon = Gtk::manage(new Gtk::Image());
  icon->set_from_icon_name(bluetooth_device_icon(device.icon), Gtk::ICON_SIZE_LARGE_TOOLBAR);
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
  auto* name = make_label(device.name.empty() ? device.address : device.name);
  name->get_style_context()->add_class("lcos-strong");
  name->set_ellipsize(Pango::ELLIPSIZE_END);
  auto* detail = make_label(bluetooth_device_status(device));
  detail->get_style_context()->add_class("lcos-row-sub");
  detail->set_ellipsize(Pango::ELLIPSIZE_END);
  text->pack_start(*name, Gtk::PACK_SHRINK);
  text->pack_start(*detail, Gtk::PACK_SHRINK);
  line->pack_start(*icon, Gtk::PACK_SHRINK);
  line->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
  row->add(*line);
  row->set_name(device.path);
  return row;
}

}  // namespace

BluetoothPage::BluetoothPage() : trusted_("_Trusted", true), scan_("_Scan", true) {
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
  form.add("Powered", powered_);
  form.add("Discoverable", discoverable_);
  for (const auto& choice : discoverable_timeout_choices()) {
    timeout_.append(std::to_string(choice.first), choice.second);
  }
  form.add("Stay discoverable for", timeout_);
  form.add("Name", name_);
  adapter->pack_start(form.grid(), Gtk::PACK_SHRINK);
  agent_note_ = make_note("Pairing codes and incoming files are asked about by the LCOS Bluetooth agent.");
  adapter->pack_start(*agent_note_, Gtk::PACK_SHRINK);
  body_->pack_start(*make_frame("Adapter", *adapter), Gtk::PACK_SHRINK);

  devices_.set_selection_mode(Gtk::SELECTION_SINGLE);
  set_accessible_name(devices_, "Bluetooth devices");
  auto* list_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  list_scroll->get_style_context()->add_class("lcos-list");
  list_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  list_scroll->set_shadow_type(Gtk::SHADOW_IN);
  list_scroll->set_size_request(-1, 160);
  list_scroll->set_propagate_natural_height(false);
  list_scroll->add(devices_);
  auto* devices = make_vbox(8);
  devices->pack_start(*list_scroll, Gtk::PACK_SHRINK);
  devices->pack_start(trusted_, Gtk::PACK_SHRINK);
  auto* actions = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  actions->get_style_context()->add_class("lcos-actions");
  auto* pair = Gtk::manage(new Gtk::Button("_Pair", true));
  pair_ = pair;
  auto* connect = Gtk::manage(new Gtk::Button("_Connect", true));
  auto* disconnect = Gtk::manage(new Gtk::Button("_Disconnect", true));
  auto* remove = Gtk::manage(new Gtk::Button("_Remove", true));
  actions->pack_start(scan_, Gtk::PACK_SHRINK);
  actions->pack_start(*pair, Gtk::PACK_SHRINK);
  actions->pack_start(*connect, Gtk::PACK_SHRINK);
  actions->pack_start(*disconnect, Gtk::PACK_SHRINK);
  actions->pack_start(*remove, Gtk::PACK_SHRINK);
  devices->pack_start(*actions, Gtk::PACK_SHRINK);
  auto* more = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  more->get_style_context()->add_class("lcos-actions");
  rename_ = Gtk::manage(new Gtk::Button("Re_name…", true));
  send_ = Gtk::manage(new Gtk::Button("Send _file…", true));
  more->pack_start(*rename_, Gtk::PACK_SHRINK);
  more->pack_start(*send_, Gtk::PACK_SHRINK);
  devices->pack_start(*more, Gtk::PACK_SHRINK);
  transfer_note_ = make_note("Files sent to this computer are saved in Downloads after you accept them.");
  devices->pack_start(*transfer_note_, Gtk::PACK_SHRINK);
  body_->pack_start(*make_frame("Devices", *devices), Gtk::PACK_SHRINK);
  page->pack_start(*body_, Gtk::PACK_SHRINK);

  powered_.property_active().signal_changed().connect([this] {
    if (freeze_ > 0 || !snapshot_.adapter) {
      return;
    }
    remember_adapter();
    const std::string error = client_.set_powered(snapshot_.adapter_info.path, powered_.get_active());
    if (!error.empty()) {
      tell(error);
      refresh();
      return;
    }
    dirty_ = true;
    pending_changed.emit();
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
    remember_adapter();
    const std::string error = client_.set_discoverable_timeout(snapshot_.adapter_info.path, seconds);
    if (!error.empty()) {
      tell(error);
      refresh();
      return;
    }
    dirty_ = true;
    pending_changed.emit();
  });
  rename_->signal_clicked().connect([this] { rename_device(); });
  send_->signal_clicked().connect([this] { send_file(); });
  discoverable_.property_active().signal_changed().connect([this] {
    if (freeze_ > 0 || !snapshot_.adapter) {
      return;
    }
    remember_adapter();
    const std::string error =
        client_.set_discoverable(snapshot_.adapter_info.path, discoverable_.get_active());
    if (!error.empty()) {
      tell(error);
      refresh();
      return;
    }
    dirty_ = true;
    pending_changed.emit();
  });
  name_.signal_activate().connect([this] {
    if (freeze_ > 0 || !snapshot_.adapter) {
      return;
    }
    remember_adapter();
    const std::string error = client_.set_name(snapshot_.adapter_info.path, name_.get_text());
    if (!error.empty()) {
      tell(error);
      return;
    }
    dirty_ = true;
    pending_changed.emit();
    refresh();
  });
  name_.signal_focus_out_event().connect([this](GdkEventFocus*) {
    if (freeze_ == 0 && snapshot_.adapter && name_.get_text() != snapshot_.adapter_info.name) {
      remember_adapter();
      const std::string error = client_.set_name(snapshot_.adapter_info.path, name_.get_text());
      if (!error.empty()) {
        tell(error);
      } else {
        dirty_ = true;
        pending_changed.emit();
      }
    }
    return false;
  });
  devices_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (freeze_ > 0) {
      return;
    }
    selected_ = row != nullptr ? std::string(row->get_name()) : std::string();
    const BtDevice* device = selected();
    Freeze freeze(freeze_);
    trusted_.set_sensitive(device != nullptr);
    trusted_.set_active(device != nullptr && device->trusted);
    sync_device_buttons();
  });
  trusted_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    const BtDevice* device = selected();
    if (device == nullptr) {
      return;
    }
    if (original_trust_.count(device->path) == 0) {
      original_trust_[device->path] = device->trusted;
    }
    const std::string error = client_.set_trusted(device->path, trusted_.get_active());
    if (!error.empty()) {
      tell(error);
      refresh();
      return;
    }
    dirty_ = true;
    pending_changed.emit();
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
  pair->signal_clicked().connect([this] {
    const BtDevice* device = selected();
    if (device == nullptr || pairing_) {
      return;
    }
    // The agent shows the code dialogs. Pair is asynchronous so this window
    // keeps drawing while the person compares codes.
    ensure_agent();
    pairing_ = true;
    pair_->set_sensitive(false);
    transfer_note_->set_text("Pairing with " + (device->name.empty() ? device->address : device->name) + "…");
    const std::weak_ptr<bool> alive = alive_;
    client_.pair_device_async(device->path, [this, alive](const std::string& error) {
      if (alive.expired()) {
        return;
      }
      pairing_ = false;
      pair_->set_sensitive(true);
      transfer_note_->set_text(error.empty() ? "Paired." : error);
      if (!error.empty() && error != "Pairing was canceled.") {
        tell(error);
      }
      refresh();
    });
  });
  connect->signal_clicked().connect([this] {
    const BtDevice* device = selected();
    if (device == nullptr) {
      return;
    }
    const std::string error = client_.connect_device(device->path);
    if (!error.empty()) {
      tell(error);
    }
    refresh();
  });
  disconnect->signal_clicked().connect([this] {
    const BtDevice* device = selected();
    if (device == nullptr) {
      return;
    }
    const std::string error = client_.disconnect_device(device->path);
    if (!error.empty()) {
      tell(error);
    }
    refresh();
  });
  remove->signal_clicked().connect([this] {
    const BtDevice* device = selected();
    if (device == nullptr || !snapshot_.adapter) {
      return;
    }
    const std::string name = device->name.empty() ? device->address : device->name;
    const std::string path = device->path;
    if (!confirm_action(*this, "Remove " + name + "?", "This forgets the device.", "_Remove")) {
      return;
    }
    const std::string error = client_.remove_device(snapshot_.adapter_info.path, path);
    if (!error.empty()) {
      tell(error);
      return;
    }
    original_trust_.erase(path);
    if (selected_ == path) {
      selected_.clear();
    }
    refresh();
  });
  show_all();
  refresh();
}

BluetoothPage::~BluetoothPage() {
  scan_timer_.disconnect();
  transfer_timer_.disconnect();
  alive_.reset();
  if (snapshot_.adapter && scans_left_ > 0) {
    client_.stop_discovery(snapshot_.adapter_info.path);
  }
}

void BluetoothPage::on_page_shown() { refresh(); }

void BluetoothPage::tell(const std::string& message) { report_error(*this, "Bluetooth", message); }

void BluetoothPage::remember_adapter() {
  if (have_adapter_ || !snapshot_.adapter) {
    return;
  }
  original_.powered = snapshot_.adapter_info.powered;
  original_.discoverable = snapshot_.adapter_info.discoverable;
  original_.timeout = snapshot_.adapter_info.discoverable_timeout;
  original_.name = snapshot_.adapter_info.name;
  have_adapter_ = true;
}

const BtDevice* BluetoothPage::selected() const {
  for (const auto& device : snapshot_.devices) {
    if (device.path == selected_) {
      return &device;
    }
  }
  return nullptr;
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
    status_->set_text(snapshot_.error.empty() ? "Bluetooth is not available." : snapshot_.error);
    show_banner(true);
    body_->set_sensitive(false);
  } else if (!snapshot_.adapter) {
    status_->set_text("No Bluetooth adapter is available.");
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
  bool found = false;
  for (auto* child : devices_.get_children()) {
    if (child->get_name() == selected_) {
      devices_.select_row(*static_cast<Gtk::ListBoxRow*>(child));
      found = true;
    }
  }
  const BtDevice* device = found ? selected() : nullptr;
  trusted_.set_sensitive(device != nullptr && snapshot_.adapter);
  trusted_.set_active(device != nullptr && device->trusted);
  scan_.set_sensitive(snapshot_.adapter && scans_left_ <= 0);
  sync_device_buttons();
  if (!settings_sample()) {
    agent_note_->set_text(bluetooth_agent_running()
                              ? "The LCOS Bluetooth agent is running. It asks for pairing codes and incoming files."
                              : "The LCOS Bluetooth agent is not running. It starts when you pair.");
  }
}

void BluetoothPage::sync_device_buttons() {
  const BtDevice* device = selected();
  const bool ready = snapshot_.adapter && snapshot_.adapter_info.powered;
  rename_->set_sensitive(ready && device != nullptr);
  send_->set_sensitive(ready && device != nullptr && device->paired && transfer_.empty());
  if (pair_ != nullptr) {
    pair_->set_sensitive(ready && device != nullptr && !device->paired && !pairing_);
  }
}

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

void BluetoothPage::rename_device() {
  const BtDevice* device = selected();
  if (device == nullptr) {
    return;
  }
  const std::string path = device->path;
  Gtk::Dialog dialog("Rename Device", true);
  if (auto* parent = dynamic_cast<Gtk::Window*>(get_toplevel())) {
    dialog.set_transient_for(*parent);
  }
  prepare_dialog(dialog);
  auto* label = make_label("The name Command Center and other apps show for " + device->address + ".");
  label->set_line_wrap(true);
  label->set_max_width_chars(44);
  dialog.get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);
  Gtk::Entry entry;
  entry.set_text(device->name);
  entry.set_activates_default(true);
  set_accessible_name(entry, "Device name");
  dialog.get_content_area()->pack_start(entry, Gtk::PACK_SHRINK);
  dialog.add_button("_Cancel", Gtk::RESPONSE_CANCEL);
  dialog.add_button("Re_name", Gtk::RESPONSE_OK);
  dialog.set_default_response(Gtk::RESPONSE_OK);
  dialog.show_all();
  if (dialog.run() != Gtk::RESPONSE_OK) {
    return;
  }
  dialog.hide();
  const std::string error = client_.set_alias(path, entry.get_text());
  if (!error.empty()) {
    tell(error);
  }
  refresh();
}

void BluetoothPage::send_file() {
  const BtDevice* device = selected();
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
  chooser.add_button("_Cancel", Gtk::RESPONSE_CANCEL);
  chooser.add_button("_Send", Gtk::RESPONSE_ACCEPT);
  if (chooser.run() != Gtk::RESPONSE_ACCEPT) {
    return;
  }
  const std::string file = chooser.get_filename();
  chooser.hide();
  std::string transfer;
  std::string session;
  const std::string error = client_.send_file(address, file, &transfer, &session);
  if (!error.empty()) {
    tell(error);
    return;
  }
  transfer_ = transfer.empty() ? std::string("sample") : transfer;
  transfer_session_ = session;
  transfer_name_ = Glib::path_get_basename(file);
  transfer_polls_ = 0;
  transfer_sent_ = 0;
  transfer_size_ = 0;
  transfer_note_->set_text("Sending " + transfer_name_ + " to " + name + "…");
  sync_device_buttons();
  transfer_timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &BluetoothPage::transfer_tick), 500);
}

bool BluetoothPage::transfer_tick() {
  unsigned long long sent = transfer_sent_;
  unsigned long long size = transfer_size_;
  const std::string status = client_.transfer_status(transfer_, &sent, &size);
  transfer_sent_ = sent;
  transfer_size_ = size;
  ++transfer_polls_;
  const bool done = status == "complete" || status == "error" || status == "gone" || transfer_polls_ > 1200;
  if (!done) {
    if (size > 0) {
      transfer_note_->set_text("Sending " + transfer_name_ + "… " + std::to_string(sent * 100 / size) + "%");
    }
    return true;
  }
  const bool all_sent = status == "complete" || (status == "gone" && size > 0 && sent >= size);
  transfer_note_->set_text(all_sent ? "Sent " + transfer_name_ + "."
                           : status == "gone" ? "The transfer of " + transfer_name_ + " ended. Check the other device."
                                              : "Sending " + transfer_name_ + " did not finish.");
  client_.end_session(transfer_session_);
  transfer_.clear();
  transfer_session_.clear();
  sync_device_buttons();
  return false;
}

bool BluetoothPage::commit_pending() {
  dirty_ = false;
  have_adapter_ = false;
  original_trust_.clear();
  pending_changed.emit();
  return true;
}

void BluetoothPage::revert_page() {
  if (!dirty_) {
    return;
  }
  if (have_adapter_ && snapshot_.adapter) {
    client_.set_powered(snapshot_.adapter_info.path, original_.powered);
    client_.set_discoverable(snapshot_.adapter_info.path, original_.discoverable);
    client_.set_discoverable_timeout(snapshot_.adapter_info.path, original_.timeout);
    if (!original_.name.empty()) {
      client_.set_name(snapshot_.adapter_info.path, original_.name);
    }
  }
  for (const auto& item : original_trust_) {
    client_.set_trusted(item.first, item.second);
  }
  dirty_ = false;
  have_adapter_ = false;
  original_trust_.clear();
  pending_changed.emit();
}

bool BluetoothPage::discard_pending() {
  if (!dirty_) {
    return false;
  }
  revert_page();
  refresh();
  return true;
}

std::string BluetoothPage::pending_detail() const {
  return dirty_ ? "Bluetooth changes have not been kept." : std::string();
}

}  // namespace lcos
