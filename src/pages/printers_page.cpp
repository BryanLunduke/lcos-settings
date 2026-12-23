// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/printers_page.hpp"
#include "i18n.hpp"

#include "pages/printer_dialogs.hpp"

#include "logic/sample.hpp"
#include "ui_util.hpp"

#include <gtkmm/image.h>
#include <gtkmm/scrolledwindow.h>
#include <glibmm/main.h>

namespace lcos {
namespace {

Gtk::Image* row_icon(const char* name) {
  auto* icon = Gtk::manage(new Gtk::Image());
  icon->set_from_icon_name(name, Gtk::ICON_SIZE_LARGE_TOOLBAR);
  return icon;
}

Gtk::ScrolledWindow* list_scroll(Gtk::ListBox& list) {
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  scroll->get_style_context()->add_class("lcos-list");
  scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  scroll->set_shadow_type(Gtk::SHADOW_IN);

  scroll->add(list);
  return scroll;
}

}  // namespace

PrintersPage::PrintersPage() {
  begin_mnemonic_page();
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  auto* page = make_vbox(8);
  scroll->add(*page);
  pack_start(*scroll, Gtk::PACK_EXPAND_WIDGET);

  auto* banner = make_empty_state("printer", "Looking for CUPS…", &status_);
  retry_ = Gtk::manage(new Gtk::Button("Check _again", true));
  retry_->set_valign(Gtk::ALIGN_CENTER);
  retry_->set_tooltip_text(_("Look for the printing service again"));
  retry_->set_no_show_all(true);
  retry_->signal_clicked().connect([this] { later([this] { refresh(); }); });
  banner->pack_start(*retry_, Gtk::PACK_SHRINK);
  page->pack_start(*banner, Gtk::PACK_SHRINK);
  page->set_margin_bottom(16);

  body_ = make_vbox(8);
  printers_.set_selection_mode(Gtk::SELECTION_SINGLE);
  printers_.get_style_context()->add_class("lcos-select");
  jobs_.set_selection_mode(Gtk::SELECTION_NONE);
  set_accessible_name(printers_, "Printers");
  set_accessible_name(jobs_, "Print jobs");
  auto* queues = make_vbox(8);
  queues->pack_start(*list_scroll(printers_), Gtk::PACK_SHRINK);
  // The row carries Test page, Options, Pause, and the rarer actions. The
  // page keeps one primary button and a quiet Refresh.
  auto* actions = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  actions->get_style_context()->add_class("lcos-actions");
  auto* add = Gtk::manage(new Gtk::Button("Add _printer…", true));
  add->get_style_context()->add_class("lcos-primary");
  add->set_tooltip_text(_("Find a printer on the network or USB, or enter its address"));
  auto* refresh_button = Gtk::manage(new Gtk::Button("_Refresh", true));
  refresh_button->set_relief(Gtk::RELIEF_NONE);
  refresh_button->get_style_context()->add_class("lcos-link-button");
  refresh_button->set_tooltip_text(_("Check the printers and jobs again"));
  actions->pack_start(*add, Gtk::PACK_SHRINK);
  actions->pack_start(*refresh_button, Gtk::PACK_SHRINK);
  advanced_ = make_advanced_button(_("Advanced Print Settings…"), AdvancedTool::Printers,
                                   [this](const std::string& error) { tell(error); });
  actions->pack_end(*advanced_, Gtk::PACK_SHRINK);
  queues->pack_start(*actions, Gtk::PACK_SHRINK);
  body_->pack_start(*make_frame(_("Printers"), *queues), Gtk::PACK_SHRINK);

  auto* queue = make_vbox(8);
  queue->pack_start(*list_scroll(jobs_), Gtk::PACK_SHRINK);
  jobs_frame_ = make_frame(_("Jobs"), *queue);
  body_->pack_start(*jobs_frame_, Gtk::PACK_SHRINK);
  page->pack_start(*body_, Gtk::PACK_SHRINK);

  printers_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (freeze_ > 0) {
      return;
    }
    selected_name_ = row != nullptr ? std::string(row->get_name()) : std::string();
    refresh();
  });
  add->signal_clicked().connect([this] {
    AddPrinterDialog dialog(dynamic_cast<Gtk::Window*>(get_toplevel()));
    NewPrinter added;
    if (dialog.ask(added)) {
      selected_name_ = added.name;
      refresh();
    }
  });
  refresh_button->signal_clicked().connect([this] { refresh(); });
  show_all();
  refresh();
}

// Row buttons run after their click returns, because the action rebuilds
// the list and so destroys the row that was clicked.
void PrintersPage::later(std::function<void()> action) {
  Glib::signal_idle().connect_once(sigc::track_obj(action, *this));
}

const PrinterRecord* PrintersPage::find(const std::string& name) const {
  for (const auto& printer : snapshot_.printers) {
    if (printer.name == name) {
      return &printer;
    }
  }
  return nullptr;
}

void PrintersPage::set_default(const std::string& name) {
  if (find(name) == nullptr) {
    return;
  }
  if (!have_default_) {
    for (const auto& item : snapshot_.printers) {
      if (item.is_default) {
        original_default_ = item.name;
      }
    }
    have_default_ = true;
  }
  const std::string error = cups_.set_default(name);
  if (!error.empty()) {
    tell(error);
    return;
  }
  dirty_ = true;
  pending_changed.emit();
  refresh();
}

void PrintersPage::toggle_pause(const std::string& name) {
  const PrinterRecord* printer = find(name);
  if (printer == nullptr) {
    return;
  }
  if (original_paused_.count(printer->name) == 0) {
    original_paused_[printer->name] = printer->paused;
  }
  const std::string error = cups_.set_paused(printer->name, !printer->paused);
  if (!error.empty()) {
    tell(error);
    return;
  }
  dirty_ = true;
  pending_changed.emit();
  refresh();
}

void PrintersPage::test_page(const std::string& name) {
  if (find(name) == nullptr) {
    return;
  }
  const std::string error = cups_.print_test_page(name);
  if (!error.empty()) {
    tell(error);
    return;
  }
  refresh();
}

void PrintersPage::remove_printer(const std::string& name) {
  if (find(name) == nullptr) {
    return;
  }
  const PrinterRecord* record = find(name);
  const std::string shown = printer_display_name(name, record->detail);
  if (!confirm_action(*this, "Remove " + shown + "?",
                      "This removes the printer from this computer. Anything still waiting to print on it is "
                      "discarded.",
                      "_Remove")) {
    return;
  }
  const std::string error = cups_.remove_printer(name);
  if (!error.empty()) {
    tell(error);
    return;
  }
  original_paused_.erase(name);
  if (selected_name_ == name) {
    selected_name_.clear();
  }
  refresh();
}

void PrintersPage::edit_options(const std::string& name) {
  if (find(name) == nullptr) {
    return;
  }
  PrinterOptions current;
  const std::string error = cups_.options(name, current);
  if (!error.empty()) {
    tell(error);
    return;
  }
  PrinterOptionsDialog dialog(dynamic_cast<Gtk::Window*>(get_toplevel()), name, current);
  if (dialog.run() != Gtk::RESPONSE_OK) {
    return;
  }
  dialog.hide();
  const PrinterOptions chosen = dialog.options();
  std::string failed = cups_.set_options(name, chosen);
  if (failed.empty() && chosen.is_default && !current.is_default) {
    failed = cups_.set_default(name);
  }
  if (!failed.empty()) {
    tell(failed);
  }
  refresh();
}

void PrintersPage::cancel_job(int id) {
  for (const auto& job : snapshot_.jobs) {
    if (job.id != id) {
      continue;
    }
    const std::string error = cups_.cancel_job(job.printer, job.id);
    if (!error.empty()) {
      tell(error);
      return;
    }
    refresh();
    return;
  }
}

Gtk::ListBoxRow* PrintersPage::printer_row(const PrinterRecord& printer) {
  // The row reads the name people gave the printer, not its CUPS queue
  // name (TEST-PASS M6); the queue name is in the tooltip.
  const std::string shown = printer_display_name(printer.name, printer.detail);
  const std::string detail = shown == printer.detail ? std::string() : printer_row_detail(printer);
  RowParts parts = make_action_row(row_icon("printer"), shown, printer_pills(printer), detail);
  parts.row->set_name(printer.name);
  parts.row->set_tooltip_text(printer_row_tooltip(printer));
  const std::string name = printer.name;
  const bool live = snapshot_.available;
  auto* test = make_row_button(_("Test page"), "Print a test page on " + shown);
  auto* options = make_row_button(_("Options…"), "Options for " + name);
  options->set_tooltip_text(_("Paper size, two-sided, color, and quality defaults"));
  auto* pause = make_row_button(printer.paused ? "Resume" : "Pause", (printer.paused ? "Resume " : "Pause ") + name);
  std::vector<RowMenuItem> more;
  if (!printer.is_default) {
    more.push_back({"Set as default", [this, name] { later([this, name] { set_default(name); }); }});
  }
  more.push_back({"Remove…", [this, name] { later([this, name] { remove_printer(name); }); }});
  // TEST-PASS L33: a "…" menu holding only Remove is a button instead.
  Gtk::Widget* menu = nullptr;
  if (more.size() == 1) {
    auto* remove = make_row_button(_("Remove…"), "Remove " + shown);
    remove->signal_clicked().connect([this, name] { later([this, name] { remove_printer(name); }); });
    menu = remove;
  } else {
    menu = make_row_menu("More actions for " + shown, more);
  }
  for (Gtk::Widget* widget : std::vector<Gtk::Widget*>{test, options, pause, menu}) {
    widget->set_sensitive(live);
    parts.actions->pack_start(*widget, Gtk::PACK_SHRINK);
  }
  test->signal_clicked().connect([this, name] { later([this, name] { test_page(name); }); });
  options->signal_clicked().connect([this, name] { later([this, name] { edit_options(name); }); });
  pause->signal_clicked().connect([this, name] { later([this, name] { toggle_pause(name); }); });
  return parts.row;
}

Gtk::ListBoxRow* PrintersPage::job_row(const PrintJob& job) {
  const std::string title = job.title.empty() ? "Print job" : job.title;
  RowParts parts = make_action_row(nullptr, title, {job_pill(job)}, job_row_summary(job));
  parts.row->set_name(std::to_string(job.id));
  parts.row->set_selectable(false);
  parts.row->set_activatable(false);
  auto* cancel = make_row_button(_("Cancel"), "Cancel job " + title);
  cancel->set_sensitive(snapshot_.available && job_can_cancel(job));
  parts.actions->pack_start(*cancel, Gtk::PACK_SHRINK);
  const int id = job.id;
  cancel->signal_clicked().connect([this, id] { later([this, id] { cancel_job(id); }); });
  return parts.row;
}

void PrintersPage::on_page_shown() { refresh(); }

void PrintersPage::tell(const std::string& message) {
  report_error(*this, "Printers", message);
}

const PrinterRecord* PrintersPage::selected() const {
  for (const auto& printer : snapshot_.printers) {
    if (printer.name == selected_name_) {
      return &printer;
    }
  }
  return snapshot_.printers.empty() ? nullptr : &snapshot_.printers.front();
}

void PrintersPage::refresh() {
  const std::string jobs_for = selected_name_;
  snapshot_ = cups_.snapshot(jobs_for, settings_sample());
  if (!snapshot_.available) {
    // Say what to do, not only what is wrong (TEST-PASS L32).
    status_->set_text(snapshot_.error.empty() || snapshot_.error == "CUPS is not running."
                          ? "The printing service (CUPS) is not running. Start it or restart the computer, "
                            "then choose Check again."
                          : snapshot_.error);
    if (auto* banner = status_->get_parent()) {
      banner->show();
    }
    if (body_ != nullptr) {
      body_->set_sensitive(false);
    }
    retry_->show();
  } else if (snapshot_.printers.empty()) {
    status_->set_text(_("No printers yet. Use Add printer to find one on the network or USB."));
    if (auto* banner = status_->get_parent()) {
      banner->show();
    }
    if (body_ != nullptr) {
      body_->set_sensitive(true);
    }
  } else {
    if (auto* banner = status_->get_parent()) {
      banner->hide();
    }
    if (body_ != nullptr) {
      body_->set_sensitive(true);
    }
  }
  if (snapshot_.available) {
    retry_->hide();
  }
  rebuild();
}

void PrintersPage::rebuild() {
  Freeze freeze(freeze_);
  for (auto* child : printers_.get_children()) {
    printers_.remove(*child);
  }
  for (auto* child : jobs_.get_children()) {
    jobs_.remove(*child);
  }
  for (const auto& printer : snapshot_.printers) {
    printers_.append(*printer_row(printer));
  }
  if (snapshot_.jobs.empty()) {
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    row->set_selectable(false);
    auto* label = make_note(snapshot_.available ? "No jobs in this queue." : "Jobs appear when CUPS is running.");
    label->set_margin_top(8);
    label->set_margin_bottom(8);
    row->add(*label);
    jobs_.append(*row);
  } else {
    for (const auto& job : snapshot_.jobs) {
      jobs_.append(*job_row(job));
    }
  }
  printers_.show_all();
  jobs_.show_all();
  // With no printers, the empty list and the empty Jobs card only repeat
  // the message above (TEST-PASS L28).
  if (Gtk::Widget* viewport = printers_.get_parent()) {
    if (Gtk::Widget* scroll = viewport->get_parent()) {
      scroll->set_visible(!snapshot_.printers.empty());
    }
  }
  if (Gtk::Widget* jobs_card = jobs_frame_) {
    jobs_card->set_visible(!snapshot_.printers.empty());
  }
  fit_list_height(printers_, 200);
  fit_list_height(jobs_, 200);
  bool found = false;
  for (auto* row : printers_.get_children()) {
    if (row->get_name() == selected_name_) {
      printers_.select_row(*static_cast<Gtk::ListBoxRow*>(row));
      found = true;
    }
  }
  if (!found && !snapshot_.printers.empty()) {
    selected_name_ = snapshot_.printers.front().name;
    if (auto* row = printers_.get_row_at_index(0)) {
      printers_.select_row(*row);
    }
  }
}

bool PrintersPage::commit_pending() {
  dirty_ = false;
  have_default_ = false;
  original_default_.clear();
  original_paused_.clear();
  pending_changed.emit();
  return true;
}

void PrintersPage::revert_page() {
  if (!dirty_) {
    return;
  }
  std::string error;
  if (have_default_) {
    error = cups_.set_default(original_default_);
  }
  for (const auto& item : original_paused_) {
    const std::string paused_error = cups_.set_paused(item.first, item.second);
    if (error.empty()) {
      error = paused_error;
    }
  }
  if (!error.empty()) {
    tell(error);
    pending_changed.emit();
    return;
  }
  dirty_ = false;
  have_default_ = false;
  original_default_.clear();
  original_paused_.clear();
  pending_changed.emit();
}

bool PrintersPage::discard_pending() {
  if (!dirty_) {
    return false;
  }
  revert_page();
  refresh();
  return true;
}

std::string PrintersPage::pending_detail() const {
  return dirty_ ? "Printer changes have not been kept." : std::string();
}

}  // namespace lcos
