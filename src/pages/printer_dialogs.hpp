// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_PRINTER_DIALOGS_HPP
#define LCOS_PRINTER_DIALOGS_HPP

#include "logic/printers.hpp"

#include <glibmm/dispatcher.h>
#include <gtkmm/box.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/expander.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/radiobutton.h>
#include <gtkmm/spinner.h>

#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lcos {

// Adds a CUPS queue without system-config-printer: devices from
// CUPS-Get-Devices (found in a worker thread so the window keeps drawing),
// or an address typed in, then IPP Everywhere or a driver from CUPS-Get-PPDs.
class AddPrinterDialog : public Gtk::Dialog {
 public:
  explicit AddPrinterDialog(Gtk::Window* parent);
  ~AddPrinterDialog() override;

  NewPrinter request() const;
  std::string validate() const;
  // Runs until the user adds a printer CUPS accepted, or cancels.
  bool ask(NewPrinter& added);

  // For tests: fills the lists as the worker would and waits for nothing.
  void use_results(const std::vector<PrinterDevice>& devices, const std::vector<PrinterDriver>& drivers);
  Gtk::Entry& uri_entry() { return uri_; }
  Gtk::Entry& name_entry() { return name_; }
  Gtk::RadioButton& driverless_radio() { return driverless_; }
  Gtk::RadioButton& driver_radio() { return pick_driver_; }
  Gtk::ComboBoxText& make_combo() { return make_; }
  Gtk::ComboBoxText& model_combo() { return model_; }
  Gtk::ListBox& device_list() { return devices_list_; }
  Gtk::Expander& address_expander() { return address_more_; }
  Gtk::CheckButton& share_check() { return shared_; }
  Gtk::Label& error_label() { return error_; }

 private:
  void search();
  void worker_done();
  void fill_devices();
  void fill_makes();
  void fill_models();
  void device_chosen();
  void sync();

  void keep_on_screen();

  // The search runs on a detached worker that owns this state, so closing
  // the dialog mid-search never waits for CUPS (CODE-REVIEW #21).
  struct Search {
    std::mutex mutex;
    std::vector<PrinterDevice> devices;
    std::vector<PrinterDriver> drivers;
    std::string error;
    AddPrinterDialog* owner = nullptr;  // main thread only; cleared on close
  };
  std::shared_ptr<Search> search_;
  std::vector<PrinterDevice> devices_;
  std::vector<PrinterDriver> drivers_;
  bool searching_ = false;
  int freeze_ = 0;

  Gtk::ListBox devices_list_;
  Gtk::Spinner spinner_;
  Gtk::Label search_state_;
  Gtk::Entry uri_;
  Gtk::RadioButton driverless_;
  Gtk::RadioButton pick_driver_;
  Gtk::ComboBoxText make_;
  Gtk::ComboBoxText model_;
  Gtk::Entry name_;
  Gtk::Entry info_;
  Gtk::Entry location_;
  Gtk::CheckButton default_;
  Gtk::CheckButton shared_;
  Gtk::Expander address_more_;
  Gtk::Label error_;
  Gtk::Box* driver_box_ = nullptr;
};

// Job defaults for one queue: paper size, two-sided, color, quality, and
// whether it is the default printer.
class PrinterOptionsDialog : public Gtk::Dialog {
 public:
  PrinterOptionsDialog(Gtk::Window* parent, const std::string& printer, const PrinterOptions& options);
  PrinterOptions options() const;
  bool make_default() const { return default_.get_active(); }

  Gtk::ComboBoxText& media_combo() { return media_; }
  Gtk::ComboBoxText& sides_combo() { return sides_; }
  Gtk::ComboBoxText& color_combo() { return color_; }
  Gtk::ComboBoxText& quality_combo() { return quality_; }

 private:
  PrinterOptions initial_;
  Gtk::ComboBoxText media_;
  Gtk::ComboBoxText sides_;
  Gtk::ComboBoxText color_;
  Gtk::ComboBoxText quality_;
  Gtk::CheckButton default_;
};

}  // namespace lcos

#endif
