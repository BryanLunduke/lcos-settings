// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_PRINTERS_PAGE_HPP
#define LCOS_PRINTERS_PAGE_HPP

#include "backends/cups_client.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/listboxrow.h>

#include <functional>

#include <map>
#include <string>

namespace lcos {

class PrintersPage : public SettingsPage {
 public:
  PrintersPage();
  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Printers";
  static constexpr const char* kSummary = "Printers, jobs, and a test page.";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  bool has_pending() const override { return dirty_; }
  bool commit_pending() override;
  void revert_page() override;
  bool discard_pending() override;
  std::string pending_detail() const override;
  void on_page_shown() override;

 private:
  void refresh();
  void rebuild();
  void tell(const std::string& message);
  const PrinterRecord* selected() const;
  const PrinterRecord* find(const std::string& name) const;
  void later(std::function<void()> action);
  void set_default(const std::string& name);
  void toggle_pause(const std::string& name);
  void test_page(const std::string& name);
  void remove_printer(const std::string& name);
  void edit_options(const std::string& name);
  void cancel_job(int id);
  Gtk::ListBoxRow* printer_row(const PrinterRecord& printer);
  Gtk::ListBoxRow* job_row(const PrintJob& job);

  CupsClient cups_;
  PrinterSnapshot snapshot_;
  std::string selected_name_;
  bool dirty_ = false;
  bool have_default_ = false;
  std::string original_default_;
  std::map<std::string, bool> original_paused_;
  int freeze_ = 0;

  Gtk::Label* status_ = nullptr;
  Gtk::Button* advanced_ = nullptr;
  // TEST-PASS L32: an action when CUPS is not running.
  Gtk::Button* retry_ = nullptr;
  Gtk::ListBox printers_;
  Gtk::ListBox jobs_;
  Gtk::Box* body_ = nullptr;
  Gtk::Widget* jobs_frame_ = nullptr;
};

}  // namespace lcos

#endif
