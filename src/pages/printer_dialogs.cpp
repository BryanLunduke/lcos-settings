// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/printer_dialogs.hpp"
#include "i18n.hpp"

#include "backends/cups_client.hpp"
#include "ui_util.hpp"

#include <gtkmm/scrolledwindow.h>

#include <algorithm>

namespace lcos {
namespace {

Gtk::ListBoxRow* device_row(const PrinterDevice& device) {
  auto* row = Gtk::manage(new Gtk::ListBoxRow());
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
  box->set_margin_top(3);
  box->set_margin_bottom(3);
  box->set_margin_start(8);
  box->set_margin_end(8);
  auto* name = make_label(printer_device_label(device));
  name->get_style_context()->add_class("lcos-strong");
  name->set_ellipsize(Pango::ELLIPSIZE_END);
  std::string detail = device.device_class == "network" ? "Network" : "Local";
  if (!device.make_model.empty() && device.make_model != "Unknown" && device.make_model != device.info) {
    detail += " · " + device.make_model;
  }
  if (printer_uri_driverless(device.uri)) {
    detail += " · No extra driver needed";
  }
  auto* line = make_label(detail);
  line->get_style_context()->add_class("lcos-row-sub");
  line->set_ellipsize(Pango::ELLIPSIZE_END);
  box->pack_start(*name, Gtk::PACK_SHRINK);
  box->pack_start(*line, Gtk::PACK_SHRINK);
  row->add(*box);
  row->set_name(device.uri);
  if (auto accessible = row->get_accessible()) {
    accessible->set_name(printer_device_label(device) + ", " + detail);
  }
  return row;
}

void prepare_error(Gtk::Label& label) {
  label.set_xalign(0);
  label.set_line_wrap(true);
  label.set_max_width_chars(56);
  label.get_style_context()->add_class("lcos-error");
}

}  // namespace

AddPrinterDialog::AddPrinterDialog(Gtk::Window* parent)
    : Gtk::Dialog("Add Printer", true),
      driverless_(_("_No extra driver needed"), true),
      pick_driver_(_("Choose a dri_ver"), true),
      default_(_("Make this the _default printer"), true),
      shared_(_("_Share this printer with other computers on the network"), true),
      address_more_(_("_Or enter an address"), true) {
  if (parent != nullptr) {
    set_transient_for(*parent);
  }
  set_resizable(false);
  begin_mnemonic_page();
  prepare_dialog(*this);
  auto* content = get_content_area();

  auto* found_title = make_label(_("Printers found"));
  found_title->get_style_context()->add_class("lcos-strong");
  content->pack_start(*found_title, Gtk::PACK_SHRINK);
  devices_list_.set_selection_mode(Gtk::SELECTION_SINGLE);
  set_accessible_name(devices_list_, "Printers found");
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  scroll->get_style_context()->add_class("lcos-list");
  scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  scroll->set_shadow_type(Gtk::SHADOW_IN);
  scroll->set_size_request(460, 88);
  scroll->add(devices_list_);
  content->pack_start(*scroll, Gtk::PACK_SHRINK);
  auto* state = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  state->pack_start(spinner_, Gtk::PACK_SHRINK);
  search_state_.set_xalign(0);
  search_state_.get_style_context()->add_class("lcos-row-sub");
  state->pack_start(search_state_, Gtk::PACK_EXPAND_WIDGET);
  auto* again = Gtk::manage(new Gtk::Button("Search a_gain", true));
  state->pack_end(*again, Gtk::PACK_SHRINK);
  content->pack_start(*state, Gtk::PACK_SHRINK);

  // Picking a found printer is the main act. Typing an address, the
  // driver, and the name live behind one disclosure, like Hidden Wi-Fi's
  // IP settings.
  FormGrid form;
  uri_.set_placeholder_text("ipp://printer.local/ipp/print");
  uri_.set_tooltip_text(_("Also socket://192.168.1.50, lpd://host/queue, or ipps://, usb:// addresses"));
  form.add(_("Address"), uri_);
  auto* drivers = make_vbox(4);
  pick_driver_.join_group(driverless_);
  driverless_.set_tooltip_text(_("Driverless (IPP Everywhere): the printer describes itself to CUPS."));
  drivers->pack_start(driverless_, Gtk::PACK_SHRINK);
  drivers->pack_start(pick_driver_, Gtk::PACK_SHRINK);
  form.add(_("Driver"), *drivers);
  driver_box_ = make_vbox(8);
  FormGrid pick;
  pick.add(_("Make"), make_);
  pick.add(_("Model"), model_);
  driver_box_->pack_start(pick.grid(), Gtk::PACK_SHRINK);
  form.add_full(*driver_box_);
  // The friendly name is what people see; the CUPS queue name is made from
  // it behind the scenes (TEST-PASS M6).
  info_.set_placeholder_text(_("Shown in print dialogs"));
  form.add(_("Name"), info_);
  location_.set_placeholder_text(_("Optional, such as Office"));
  form.add(_("Location"), location_);
  auto* more = make_vbox(8);
  more->set_margin_top(2);
  more->pack_start(form.grid(), Gtk::PACK_SHRINK);
  // On a short screen the address and driver part scrolls instead of
  // pushing Add and Cancel off the bottom (TEST-PASS H3).
  auto* more_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  more_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  more_scroll->set_propagate_natural_height(true);
  int room = 600;
  if (auto screen = Gdk::Screen::get_default()) {
    const Gdk::Rectangle area = screen->get_monitor_workarea(screen->get_primary_monitor());
    room = area.get_height();
  }
  more_scroll->set_max_content_height(std::max(160, room - 400));
  more_scroll->add(*more);
  address_more_.add(*more_scroll);
  address_more_.get_style_context()->add_class("lcos-more");
  content->pack_start(address_more_, Gtk::PACK_SHRINK);
  FormGrid after;
  after.add_control(default_);
  shared_.set_active(false);
  after.add_control(shared_);
  content->pack_start(after.grid(), Gtk::PACK_SHRINK);
  prepare_error(error_);
  content->pack_start(error_, Gtk::PACK_SHRINK);

  add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
  add_button("A_dd", Gtk::RESPONSE_OK);
  set_default_response(Gtk::RESPONSE_OK);

  again->signal_clicked().connect([this] { search(); });
  devices_list_.signal_row_selected().connect([this](Gtk::ListBoxRow*) {
    if (freeze_ == 0) {
      device_chosen();
    }
  });
  uri_.signal_changed().connect([this] {
    // A stale "choose a printer" error goes once there is an address.
    error_.hide();
    if (freeze_ == 0) {
      sync();
    }
  });
  info_.signal_changed().connect([this] { error_.hide(); });
  driverless_.signal_toggled().connect([this] { sync(); });
  make_.signal_changed().connect([this] { fill_models(); });
  show_all();
  error_.hide();
  pick_driver_.set_active(false);
  driverless_.set_active(true);
  sync();
  uniquify_mnemonics(*this);
}

AddPrinterDialog::~AddPrinterDialog() {
  // The worker finishes on its own and drops its results.
  if (search_) {
    search_->owner = nullptr;
  }
}

void AddPrinterDialog::search() {
  if (searching_) {
    return;
  }
  searching_ = true;
  spinner_.start();
  search_state_.set_text(_("Looking for printers…"));
  if (search_) {
    search_->owner = nullptr;
  }
  search_ = std::make_shared<Search>();
  search_->owner = this;
  auto state = search_;
  std::thread([state] {
    CupsClient cups;
    std::string error;
    std::vector<PrinterDevice> devices = cups.devices(8, &error);
    std::string driver_error;
    std::vector<PrinterDriver> drivers = cups.drivers(&driver_error);
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->devices = std::move(devices);
      state->drivers = std::move(drivers);
      state->error = error.empty() ? driver_error : error;
    }
    g_idle_add_full(
        G_PRIORITY_DEFAULT_IDLE,
        [](gpointer user) -> gboolean {
          auto* held = static_cast<std::shared_ptr<Search>*>(user);
          if (AddPrinterDialog* owner = (*held)->owner) {
            owner->worker_done();
          }
          return G_SOURCE_REMOVE;
        },
        new std::shared_ptr<Search>(state), [](gpointer user) { delete static_cast<std::shared_ptr<Search>*>(user); });
  }).detach();
}

void AddPrinterDialog::worker_done() {
  searching_ = false;
  spinner_.stop();
  std::string error;
  {
    std::lock_guard<std::mutex> lock(search_->mutex);
    error = search_->error;
    // Sorted, de-duplicated and filtered like the test path (CODE-REVIEW #20).
    devices_ = sort_printer_devices(search_->devices);
    drivers_ = search_->drivers;
  }
  fill_devices();
  fill_makes();
  if (!error.empty()) {
    search_state_.set_text(error);
  } else if (devices_.empty()) {
    search_state_.set_text(_("No printers found. Enter the printer's address below."));
    address_more_.set_expanded(true);
  } else {
    search_state_.set_text(printer_found_text(devices_.size()));
  }
}

void AddPrinterDialog::use_results(const std::vector<PrinterDevice>& devices,
                                   const std::vector<PrinterDriver>& drivers) {
  devices_ = sort_printer_devices(devices);
  drivers_ = drivers;
  spinner_.stop();
  fill_devices();
  fill_makes();
  search_state_.set_text(printer_found_text(devices_.size()));
}

void AddPrinterDialog::fill_devices() {
  Freeze freeze(freeze_);
  for (auto* child : devices_list_.get_children()) {
    devices_list_.remove(*child);
  }
  for (const auto& device : devices_) {
    devices_list_.append(*device_row(device));
  }
  devices_list_.show_all();
}

void AddPrinterDialog::fill_makes() {
  const std::string current = make_.get_active_id();
  make_.remove_all();
  for (const auto& make : driver_makes(drivers_)) {
    make_.append(make, make);
  }
  if (!current.empty()) {
    make_.set_active_id(current);
  }
  if (make_.get_active_row_number() < 0) {
    make_.set_active(0);
  }
  fill_models();
}

void AddPrinterDialog::fill_models() {
  model_.remove_all();
  for (const auto& driver : drivers_for_make(drivers_, make_.get_active_id())) {
    model_.append(driver.name, driver.make_model);
  }
  model_.set_active(0);
}

void AddPrinterDialog::device_chosen() {
  auto* row = devices_list_.get_selected_row();
  if (row == nullptr) {
    return;
  }
  const std::string uri = row->get_name();
  const PrinterDevice* device = nullptr;
  for (const auto& item : devices_) {
    if (item.uri == uri) {
      device = &item;
    }
  }
  if (device == nullptr) {
    return;
  }
  error_.hide();
  {
    Freeze freeze(freeze_);
    uri_.set_text(device->uri);
    info_.set_text(printer_device_label(*device));
    if (location_.get_text().empty()) {
      location_.set_text(device->location);
    }
  }
  const std::string make = printer_make_guess(*device);
  if (!make.empty()) {
    for (const auto& known : driver_makes(drivers_)) {
      if (g_ascii_strcasecmp(known.c_str(), make.c_str()) == 0) {
        make_.set_active_id(known);
      }
    }
  }
  driverless_.set_active(printer_uri_driverless(device->uri));
  pick_driver_.set_active(!printer_uri_driverless(device->uri));
  sync();
}

void AddPrinterDialog::sync() {
  const bool can_driverless = uri_.get_text().empty() || printer_uri_driverless(uri_.get_text());
  driverless_.set_sensitive(can_driverless);
  if (!can_driverless && driverless_.get_active()) {
    pick_driver_.set_active(true);
  }
  driver_box_->set_visible(pick_driver_.get_active());
  // A printer that needs a driver cannot be added without opening this.
  if (pick_driver_.get_active() && !uri_.get_text().empty()) {
    address_more_.set_expanded(true);
  }
  resize(1, 1);
  Glib::signal_idle().connect_once(sigc::track_obj([this] { keep_on_screen(); }, *this));
}

// After the dialog grows, move it up so its buttons stay on screen.
void AddPrinterDialog::keep_on_screen() {
  if (!get_mapped()) {
    return;
  }
  auto window = get_window();
  auto screen = get_screen();
  if (!window || !screen) {
    return;
  }
  const Gdk::Rectangle area = screen->get_monitor_workarea(screen->get_monitor_at_window(window));
  int x = 0;
  int y = 0;
  get_position(x, y);
  int width = 0;
  int height = 0;
  get_size(width, height);
  const int frame = 40;  // title bar and border, roughly
  const int bottom = area.get_y() + area.get_height();
  if (y + height + frame > bottom) {
    move(x, std::max(area.get_y(), bottom - height - frame));
  }
}

NewPrinter AddPrinterDialog::request() const {
  NewPrinter printer;
  printer.uri = uri_.get_text();
  printer.name = name_.get_text();
  if (printer.name.empty() && !printer.uri.empty()) {
    printer.name = printer_queue_name(info_.get_text().empty() ? std::string("Printer") : std::string(info_.get_text()));
  }
  printer.shared = shared_.get_active();
  printer.info = info_.get_text();
  printer.location = location_.get_text();
  printer.set_default = default_.get_active();
  printer.driver = driverless_.get_active() ? std::string(kDriverless) : std::string(model_.get_active_id());
  return printer;
}

std::string AddPrinterDialog::validate() const {
  const NewPrinter printer = request();
  std::string error = printer_uri_error(printer.uri);
  if (error.empty()) {
    error = printer_queue_error(printer.name);
  }
  if (error.empty() && printer.driver.empty()) {
    error = drivers_.empty() ? "CUPS has no drivers installed. Use a driverless (IPP) printer, or install "
                               "the printer-driver package for this printer."
                             : "Choose a driver for this printer.";
  }
  if (error.empty() && printer.driver == kDriverless && !printer_uri_driverless(printer.uri)) {
    error = "Driverless printing needs an IPP address. Choose a driver for this printer.";
  }
  return error;
}

bool AddPrinterDialog::ask(NewPrinter& added) {
  search();
  while (true) {
    if (run() != Gtk::RESPONSE_OK) {
      hide();
      return false;
    }
    std::string error = validate();
    if (error.empty()) {
      NewPrinter printer = request();
      CupsClient cups;
      // Never modify an existing queue by adding one with the same name.
      std::vector<std::string> taken;
      for (const auto& existing : cups.snapshot({}, false).printers) {
        taken.push_back(existing.name);
      }
      printer.name = printer_unique_queue_name(printer.name, taken);
      error = cups.add_printer(printer);
      if (error.empty()) {
        added = printer;
        hide();
        return true;
      }
    }
    error_.set_text(error);
    error_.show();
    address_more_.set_expanded(true);
  }
}

PrinterOptionsDialog::PrinterOptionsDialog(Gtk::Window* parent, const std::string& printer,
                                           const PrinterOptions& options)
    : Gtk::Dialog("Printer Options", true), initial_(options), default_(_("Default _printer"), true) {
  if (parent != nullptr) {
    set_transient_for(*parent);
  }
  set_resizable(false);
  begin_mnemonic_page();
  prepare_dialog(*this);
  auto* content = get_content_area();
  auto* title = make_label(printer);
  title->get_style_context()->add_class("lcos-strong");
  content->pack_start(*title, Gtk::PACK_SHRINK);
  content->pack_start(*make_note(_("These are the defaults for new print jobs. Apps can still change them per job.")),
                      Gtk::PACK_SHRINK);
  FormGrid form;
  auto fill = [](Gtk::ComboBoxText& combo, const std::vector<std::string>& values, const std::string& current,
                 std::string (*label)(const std::string&)) {
    for (const auto& value : values) {
      combo.append(value, label(value));
    }
    if (!current.empty() && std::find(values.begin(), values.end(), current) == values.end()) {
      combo.append(current, label(current));
    }
    combo.set_active_id(current);
    if (combo.get_active_row_number() < 0) {
      combo.set_active(0);
    }
    combo.set_sensitive(values.size() > 1);
  };
  fill(media_, options.media_supported, options.media, media_label);
  fill(sides_, options.sides_supported, options.sides, sides_label);
  fill(color_, options.color_supported, options.color_mode, color_mode_label);
  for (int quality : options.quality_supported) {
    quality_.append(std::to_string(quality), quality_label(quality));
  }
  if (options.quality_supported.empty()) {
    quality_.append("0", quality_label(0));
  }
  quality_.set_active_id(std::to_string(options.quality));
  if (quality_.get_active_row_number() < 0) {
    quality_.set_active(0);
  }
  quality_.set_sensitive(options.quality_supported.size() > 1);
  form.add(_("Paper size"), media_);
  form.add(_("Two-sided"), sides_);
  form.add(_("Color"), color_);
  form.add(_("Quality"), quality_);
  default_.set_active(options.is_default);
  form.add_control(default_);
  content->pack_start(form.grid(), Gtk::PACK_SHRINK);
  add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
  add_button(_("_Save"), Gtk::RESPONSE_OK);
  set_default_response(Gtk::RESPONSE_OK);
  show_all();
  uniquify_mnemonics(*this);
}

PrinterOptions PrinterOptionsDialog::options() const {
  PrinterOptions out = initial_;
  out.media = media_.get_active_id();
  out.sides = sides_.get_active_id();
  out.color_mode = color_.get_active_id();
  try {
    out.quality = std::stoi(std::string(quality_.get_active_id()));
  } catch (const std::exception&) {
    out.quality = 0;
  }
  out.is_default = default_.get_active();
  return out;
}

}  // namespace lcos
