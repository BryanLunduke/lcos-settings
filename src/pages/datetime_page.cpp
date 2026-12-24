// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/datetime_page.hpp"
#include "i18n.hpp"

#include "logic/helper_status.hpp"
#include "logic/system_model.hpp"
#include "ui_util.hpp"

#include <glibmm/main.h>

#include <dirent.h>
#include <unistd.h>

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/scrolledwindow.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace lcos {
namespace {

std::string read_text(const std::string& path) {
  std::ifstream in(path);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
    text.pop_back();
  }
  return text;
}

void collect_zones(const std::string& root, const std::string& prefix, std::vector<std::string>& out) {
  DIR* directory = opendir(root.c_str());
  if (directory == nullptr) {
    return;
  }
  while (const dirent* item = readdir(directory)) {
    const std::string name = item->d_name;
    if (name.empty() || name[0] == '.' || name == "posix" || name == "right" || name == "leapseconds" ||
        name == "tzdata.zi" || name == "zone.tab" || name == "zone1970.tab" || name == "zonenow.tab" ||
        name == "iso3166.tab") {
      continue;
    }
    const std::string path = root + "/" + name;
    const std::string zone = prefix.empty() ? name : prefix + "/" + name;
    if (item->d_type == DT_DIR) {
      collect_zones(path, zone, out);
    } else if (valid_timezone_name(zone)) {
      out.push_back(zone);
    }
  }
  closedir(directory);
}

}  // namespace

DateTimePage::DateTimePage(XfconfStore& store, PrivSession& session, Gtk::Window& parent)
    : store_(store),
      session_(session),
      parent_(parent),
      hour24_("24-hour clock"),
      hour12_("12-hour clock") {
  begin_mnemonic_page();
  hour12_.join_group(hour24_);
  hour_.set_range(0, 23);
  minute_.set_range(0, 59);
  second_.set_range(0, 59);
  for (Gtk::SpinButton* spin : {&hour_, &minute_, &second_}) {
    spin->set_increments(1, 1);
    spin->set_digits(0);
    spin->set_numeric(true);
    spin->set_wrap(true);
  }
  ntp_.set_label(_("Set the time automatically"));
  zone_store_ = Gtk::ListStore::create(zone_columns_);
  zones_view_.set_model(zone_store_);
  zones_view_.append_column(_("Time zone"), zone_columns_.name);
  zones_view_.set_headers_visible(false);
  set_accessible_name(zones_view_, "Time zones");
  set_accessible_name(calendar_, "Date");
  search_.set_placeholder_text(_("Search regions and cities"));
  set_accessible_name(search_, "Search time zones");

  auto* scroll_page = make_vbox(8);
  scroll_page->set_border_width(0);
  now_ = make_label("");
  now_->set_line_wrap(true);
  scroll_page->pack_start(*make_frame(_("Current time"), *now_), Gtk::PACK_SHRINK);

  auto* zone_box = make_vbox(6);
  zone_now_ = make_label(_("Current time zone:"));
  zone_now_->set_line_wrap(true);
  zone_box->pack_start(*zone_now_, Gtk::PACK_SHRINK);
  zone_box->pack_start(search_, Gtk::PACK_SHRINK);
  auto* zone_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  zone_scroll_ = zone_scroll;
  prepare_page_scroll(*zone_scroll);
  zone_scroll->set_shadow_type(Gtk::SHADOW_IN);
  zone_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  zone_scroll->set_size_request(-1, 240);
  zone_scroll->add(zones_view_);
  zone_box->pack_start(*zone_scroll, Gtk::PACK_SHRINK);
  // The zone changes as soon as you choose it (double-click or Set); the
  // page is a live page with Close in the footer (TEST-PASS L44, M1).
  auto* set_zone = Gtk::manage(new Gtk::Button("_Set time zone", true));
  set_zone->set_halign(Gtk::ALIGN_START);
  zone_box->pack_start(*set_zone, Gtk::PACK_SHRINK);
  scroll_page->pack_start(*make_frame(_("Time zone"), *zone_box), Gtk::PACK_SHRINK);

  // The switch, the date, the time fields, and Set share the caption and
  // control columns of the other pages.
  auto* set_box = make_vbox(8);
  FormGrid date_form;
  date_form.add_control(ntp_);
  date_form.add(_("Date"), calendar_)->set_valign(Gtk::ALIGN_START);
  set_box->pack_start(date_form.grid(), Gtk::PACK_SHRINK);
  FormGrid clock_form;
  clock_form.add(_("Hour"), hour_);
  clock_form.add(_("Minute"), minute_);
  clock_form.add(_("Second"), second_);
  manual_time_ = &clock_form.grid();
  set_box->pack_start(*manual_time_, Gtk::PACK_SHRINK);
  auto* set_button = Gtk::manage(new Gtk::Button("Set date and time"));
  set_button->set_halign(Gtk::ALIGN_START);
  set_time_ = set_button;
  FormGrid set_form;
  set_form.add_control(*set_button);
  // TEST-PASS L44: wraps inside the card and says what it means for you.
  auto* ntp_note = make_note(
      _("Automatic time keeps the clock right over the internet. Turn it off to set the date and time by hand."));
  set_form.add_full(*ntp_note);
  set_box->pack_start(set_form.grid(), Gtk::PACK_SHRINK);
  scroll_page->pack_start(*make_frame(_("Date and time"), *set_box), Gtk::PACK_SHRINK);

  FormGrid format_form;
  format_form.add_control(hour24_);
  format_form.add_control(hour12_);
  clock_note_ = make_note("");
  format_form.add_control(*clock_note_);
  scroll_page->pack_start(*make_frame(_("Panel clock"), format_form.grid()), Gtk::PACK_SHRINK);
  pack_start(*make_page_scroll(*scroll_page), Gtk::PACK_EXPAND_WIDGET);

  search_.signal_changed().connect([this] { show_zones(); });
  zones_view_.signal_map().connect([this] {
    if (!pending_scroll_.empty() || !zone_placed_) {
      ensure_selected_zone_visible();
    }
  });
  // Scroll after the final layout allocation so the selected row is fully
  // on screen at 1100×720, 1024×768, and scale 2. A later visit leaves the
  // user's scroll position alone.
  zones_view_.signal_size_allocate().connect([this](Gtk::Allocation&) {
    fit_zone_viewport();
    if (!pending_scroll_.empty() || !zone_placed_) {
      ensure_selected_zone_visible();
    } else {
      snap_zone_rows();
    }
  });
  auto apply_selected = [this] {
    auto iter = zones_view_.get_selection()->get_selected();
    if (!iter) {
      return;
    }
    apply_zone(static_cast<Glib::ustring>((*iter)[zone_columns_.name]));
  };
  zones_view_.signal_row_activated().connect(
      [apply_selected](const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*) { apply_selected(); });
  set_zone->signal_clicked().connect(apply_selected);
  ntp_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    const PrivResult result = session_.run({"set-ntp", ntp_.get_active() ? "on" : "off"});
    if (!result.ok) {
      tell(result.error);
    }
    load_clock();
  });
  set_button->signal_clicked().connect([this] {
    if (ntp_.get_active()) {
      tell(_("Turn off automatic time before setting the clock."));
      return;
    }
    guint year = 0;
    guint month = 0;
    guint day = 0;
    calendar_.get_date(year, month, day);
    char date[16];
    std::snprintf(date, sizeof(date), "%04u-%02u-%02u", year, month + 1, day);
    char clock[16];
    std::snprintf(clock, sizeof(clock), "%02d:%02d:%02d", hour_.get_value_as_int(),
                  minute_.get_value_as_int(), second_.get_value_as_int());
    const PrivResult result = session_.run({"set-time", date, clock});
    if (!result.ok) {
      tell(result.error);
    }
    load_clock();
  });
  auto write_clock = [this](HourClock clock) {
    if (freeze_ > 0 || clock_property_.empty()) {
      return;
    }
    store_.set_string("xfce4-panel", clock_property_, clock_format_for(clock, clock_seconds_));
  };
  hour24_.signal_toggled().connect([this, write_clock] {
    if (hour24_.get_active()) {
      write_clock(HourClock::Hour24);
    }
  });
  hour12_.signal_toggled().connect([this, write_clock] {
    if (hour12_.get_active()) {
      write_clock(HourClock::Hour12);
    }
  });

  load_zones();
  load_clock();
  // The clock ticks only while the page is on screen. It used to tick for
  // the whole session, and setting a hidden label every second kept the
  // window relaying out. Disconnected in the destructor as well: leaving it
  // connected updates the clock label after the window has been deleted.
  now_->signal_map().connect([this] {
    tick_clock();
    clock_timer_.disconnect();
    clock_timer_ = Glib::signal_timeout().connect(
        [this]() {
          tick_clock();
          return true;
        },
        1000);
  });
  now_->signal_unmap().connect([this] { clock_timer_.disconnect(); });
}

void DateTimePage::tick_clock() {
  const std::time_t now = std::time(nullptr);
  std::tm local {};
  if (localtime_r(&now, &local) == nullptr) {
    return;
  }
  char pretty[128];
  std::strftime(pretty, sizeof(pretty), "%A", &local);
  const std::string weekday = pretty;
  std::strftime(pretty, sizeof(pretty), "%B", &local);
  const std::string month = pretty;
  std::strftime(pretty, sizeof(pretty), "%H:%M:%S", &local);
  const std::string clock = pretty;
  const std::string line = weekday + " " + std::to_string(local.tm_mday) + " " + month + " " +
                           std::to_string(local.tm_year + 1900) + ", " + clock;
  if (now_ != nullptr) {
    now_->set_text(line);
  }
}

DateTimePage::~DateTimePage() {
  now_ = nullptr;
  if (clock_timer_.connected()) {
    clock_timer_.disconnect();
  }
  zones_idle_.disconnect();
  zone_snap_idle_.disconnect();
}

void DateTimePage::tell(const std::string& message) {
  if (message.empty() || authentication_was_dismissed(message)) {
    return;
  }
  Gtk::MessageDialog dialog(parent_, message, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
  dialog.run();
}

bool DateTimePage::chrony_enabled() const { return chrony_is_enabled(); }

std::string DateTimePage::current_zone() const {
  char target[4096];
  const ssize_t n = ::readlink("/etc/localtime", target, sizeof(target) - 1);
  if (n > 0) {
    target[n] = '\0';
    const std::string zone = timezone_from_localtime(target);
    if (!zone.empty()) {
      return zone;
    }
  }
  return read_text("/etc/timezone");
}

bool DateTimePage::discard_pending() {
  bool any = false;
  for (const char* action : {"set-timezone", "set-time", "set-ntp"}) {
    if (!session_.action_open(action)) {
      continue;
    }
    any = true;
    const PrivResult result = session_.revert_action(action);
    if (!result.ok) {
      tell(result.error.empty() ? "The change could not be restored." : result.error);
      return false;
    }
  }
  if (!any) {
    return false;
  }
  on_page_shown();
  return true;
}

void DateTimePage::load_zones() {
  zones_.clear();
  collect_zones("/usr/share/zoneinfo", "", zones_);
  zones_.erase(std::remove_if(zones_.begin(), zones_.end(),
                              [](const std::string& zone) { return !timezone_listed(zone); }),
               zones_.end());
  std::sort(zones_.begin(), zones_.end());
  zones_listed_ = false;
  show_zones();
}

void DateTimePage::show_zones() {
  Freeze freeze(freeze_);
  const std::string current = current_zone();
  const std::string query = search_.get_text();
  std::string needle = query;
  for (char& c : needle) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  Gtk::TreeModel::iterator selected;
  // Same list as last time (the page is shown, then shown again from an
  // idle): keep the rows and only move the selection. Refilling about 600
  // rows twice on every visit was most of this page's switch time.
  if (zones_listed_ && query == listed_query_) {
    // The system zone is the one the list last showed: leave the user's
    // pick (chosen but not set yet) and where the list was scrolled alone
    // (TEST-PASS L1). Only a new system zone moves the selection.
    if (current == shown_zone_) {
      return;
    }
    shown_zone_ = current;
    for (auto row : zone_store_->children()) {
      const Glib::ustring name = (*row)[zone_columns_.name];
      if (name == current || (name == "UTC" && current == "Etc/UTC")) {
        selected = row;
        break;
      }
    }
    if (selected) {
      zones_view_.get_selection()->select(selected);
      scroll_to_zone(selected);
    } else {
      zones_view_.get_selection()->unselect_all();
    }
    return;
  }
  zone_store_->clear();
  zones_listed_ = true;
  listed_query_ = query;
  shown_zone_ = current;
  for (const auto& zone : zones_) {
    std::string folded = zone;
    for (char& c : folded) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (!needle.empty() && folded.find(needle) == std::string::npos) {
      continue;
    }
    auto row = zone_store_->append();
    (*row)[zone_columns_.name] = zone;
    if (zone == current || (zone == "UTC" && current == "Etc/UTC")) {
      selected = row;
    }
  }
  if (selected) {
    zones_view_.get_selection()->select(selected);
    scroll_to_zone(selected);
  }
}

// A scroll asked for while the list is hidden waits until it is shown. A
// pending scroll in a hidden GtkTreeView kept the window repainting about 20
// times a second for the rest of the session.
void DateTimePage::scroll_to_zone(const Gtk::TreeModel::iterator& row) {
  pending_scroll_ = zone_store_->get_path(row);
  zone_placed_ = false;
  scroll_tries_ = 0;
  zone_snap_idle_.disconnect();
  // Retry until the list is realized and allocated. A timeout that ran
  // while the page was still hidden used to drop the pending scroll, so
  // the later visit left UTC off-screen.
  zone_snap_idle_ = Glib::signal_timeout().connect(
      sigc::track_obj(
          [this] {
            ++scroll_tries_;
            ensure_selected_zone_visible();
            if (pending_scroll_.empty() && zone_placed_) {
              return false;
            }
            return scroll_tries_ < 40;
          },
          *this),
      50);
  if (zones_view_.get_mapped() && zones_view_.get_realized() &&
      zones_view_.get_allocated_height() >= 8) {
    ensure_selected_zone_visible();
  }
}

void DateTimePage::ensure_selected_zone_visible() {
  Gtk::TreeModel::Path path = pending_scroll_;
  if (path.empty()) {
    auto iter = zones_view_.get_selection()->get_selected();
    if (!iter) {
      return;
    }
    path = zone_store_->get_path(iter);
  }
  if (path.empty()) {
    return;
  }
  if (!zones_view_.get_mapped() || !zones_view_.get_realized() ||
      zones_view_.get_column(0) == nullptr || zones_view_.get_allocated_height() < 8) {
    pending_scroll_ = path;
    return;
  }
  fit_zone_viewport();
  // Align the chosen zone to the top of the list so the first visible row
  // is never cut in half. Centering with 0.5 left a partial row above it.
  zones_view_.scroll_to_row(path, 0.0);
  Gdk::Rectangle area;
  zones_view_.get_background_area(path, *zones_view_.get_column(0), area);
  int tree_x = 0;
  int tree_y = 0;
  zones_view_.convert_bin_window_to_tree_coords(area.get_x(), area.get_y(), tree_x, tree_y);
  if (auto adj = zones_view_.get_vadjustment()) {
    Gdk::Rectangle vis;
    zones_view_.get_visible_rect(vis);
    const int view_h = vis.get_height() > 0 ? vis.get_height() : 240;
    const int row_h = std::max(1, area.get_height());
    const double max_value = std::max(adj->get_lower(), adj->get_upper() - adj->get_page_size());
    double target = static_cast<double>(tree_y);
    // If the row cannot sit at the top, park it fully inside the bottom.
    if (target > max_value) {
      target = std::max(adj->get_lower(), static_cast<double>(tree_y + row_h - view_h));
    }
    adj->set_value(std::min(max_value, std::max(adj->get_lower(), target)));
    Gdk::Rectangle placed;
    zones_view_.get_background_area(path, *zones_view_.get_column(0), placed);
    zones_view_.get_visible_rect(vis);
    const int placed_h = vis.get_height() > 0 ? vis.get_height() : view_h;
    if (placed.get_height() > 0 && placed.get_y() + placed.get_height() > placed_h) {
      adj->set_value(std::min(max_value, adj->get_value() + (placed.get_y() + placed.get_height() - placed_h)));
    }
    // GtkTreeView snaps the adjustment to a row boundary. The last zone
    // (UTC) then sits a few pixels past the bottom. Park at the true end
    // so that row is fully inside the viewport.
    zones_view_.get_background_area(path, *zones_view_.get_column(0), placed);
    zones_view_.get_visible_rect(vis);
    const int again_h = vis.get_height() > 0 ? vis.get_height() : placed_h;
    if (placed.get_height() > 0 && placed.get_y() + placed.get_height() > again_h) {
      adj->set_value(max_value);
    }
  }
  snap_zone_rows();
  Gtk::TreeModel::Path vis_start;
  Gtk::TreeModel::Path vis_end;
  const bool ranged = zones_view_.get_visible_range(vis_start, vis_end) && !vis_start.empty();
  Gdk::Rectangle cell;
  zones_view_.get_background_area(path, *zones_view_.get_column(0), cell);
  Gdk::Rectangle vis;
  zones_view_.get_visible_rect(vis);
  const int view_h = vis.get_height() > 0 ? vis.get_height() : zones_view_.get_allocated_height();
  const bool visible = ranged && path >= vis_start && path <= vis_end && cell.get_height() > 0 &&
                       cell.get_y() >= 0 && cell.get_y() + cell.get_height() <= view_h;
  if (!visible) {
    pending_scroll_ = path;
    zone_placed_ = false;
    return;
  }
  pending_scroll_ = Gtk::TreeModel::Path();
  zone_placed_ = true;
}

void DateTimePage::fit_zone_viewport() {
  if (zone_scroll_ == nullptr || !zones_view_.get_mapped() || zones_view_.get_column(0) == nullptr) {
    return;
  }
  Gtk::TreeModel::Path probe;
  Gtk::TreeModel::Path end;
  if (!zones_view_.get_visible_range(probe, end) || probe.empty()) {
    if (!zone_store_ || zone_store_->children().empty()) {
      return;
    }
    probe = Gtk::TreeModel::Path("0");
  }
  Gdk::Rectangle cell;
  zones_view_.get_background_area(probe, *zones_view_.get_column(0), cell);
  const int row_h = cell.get_height();
  if (row_h < 8) {
    return;
  }
  Gdk::Rectangle vis;
  zones_view_.get_visible_rect(vis);
  const int view_h = vis.get_height();
  if (view_h < row_h) {
    return;
  }
  const int rem = view_h % row_h;
  if (rem == 0) {
    return;
  }
  // A viewport that is not a whole number of rows always clips either the
  // first visible row or the last one (UTC). Trim the leftover pixels.
  const int next = std::max(row_h, zone_scroll_->get_allocated_height() - rem);
  int min_w = -1;
  int min_h = -1;
  zone_scroll_->get_size_request(min_w, min_h);
  if (min_h != next) {
    zone_scroll_->set_size_request(-1, next);
  }
}

void DateTimePage::snap_zone_rows() {
  if (!zones_view_.get_mapped() || zones_view_.get_column(0) == nullptr) {
    return;
  }
  Gtk::TreeModel::Path start;
  Gtk::TreeModel::Path end;
  if (!zones_view_.get_visible_range(start, end) || start.empty()) {
    return;
  }
  Gdk::Rectangle cell;
  zones_view_.get_background_area(start, *zones_view_.get_column(0), cell);
  // bin_window y is negative when the first visible row is cut off at the top.
  if (cell.get_y() >= 0) {
    return;
  }
  auto adjustment = zones_view_.get_vadjustment();
  if (!adjustment) {
    return;
  }
  const double snapped =
      std::max(adjustment->get_lower(), adjustment->get_value() + static_cast<double>(cell.get_y()));
  // Keep the selected zone fully visible. Snapping the first row used to
  // push UTC back under the bottom edge of the list.
  if (auto selected = zones_view_.get_selection()->get_selected()) {
    const Gtk::TreeModel::Path path = zone_store_->get_path(selected);
    Gdk::Rectangle chosen;
    zones_view_.get_background_area(path, *zones_view_.get_column(0), chosen);
    Gdk::Rectangle vis;
    zones_view_.get_visible_rect(vis);
    const int view_h = vis.get_height() > 0 ? vis.get_height() : zones_view_.get_allocated_height();
    const double delta = snapped - adjustment->get_value();
    if (chosen.get_height() > 0 && chosen.get_y() + chosen.get_height() - delta > view_h) {
      return;
    }
  }
  adjustment->set_value(snapped);
}

void DateTimePage::load_clock() {
  Freeze freeze(freeze_);
  const std::time_t now = std::time(nullptr);
  const std::tm local = *std::localtime(&now);
  char pretty[128];
  std::strftime(pretty, sizeof(pretty), "%A", &local);
  const std::string weekday = pretty;
  std::strftime(pretty, sizeof(pretty), "%B", &local);
  const std::string month = pretty;
  std::strftime(pretty, sizeof(pretty), "%H:%M:%S", &local);
  const std::string line = weekday + " " + std::to_string(local.tm_mday) + " " + month + " " +
                           std::to_string(local.tm_year + 1900) + ", " + pretty;
  if (now_ != nullptr) {
    now_->set_text(line);
  }
  const bool automatic = chrony_is_enabled();
  ntp_.set_active(automatic);
  // While chrony owns the clock the manual controls are not usable. Hiding
  // them avoids an insensitive calendar that still looks active in Dark.
  const bool manual = !automatic;
  calendar_.set_sensitive(manual);
  hour_.set_sensitive(manual);
  minute_.set_sensitive(manual);
  second_.set_sensitive(manual);
  calendar_.set_no_show_all(automatic);
  hour_.set_no_show_all(automatic);
  minute_.set_no_show_all(automatic);
  second_.set_no_show_all(automatic);
  if (manual_time_ != nullptr) {
    manual_time_->set_no_show_all(automatic);
    manual_time_->set_visible(manual);
  }
  if (set_time_ != nullptr) {
    set_time_->set_no_show_all(automatic);
    set_time_->set_visible(manual);
  }
  calendar_.set_visible(manual);
  calendar_.select_month(static_cast<guint>(local.tm_mon), static_cast<guint>(local.tm_year + 1900));
  calendar_.select_day(static_cast<guint>(local.tm_mday));
  hour_.set_value(local.tm_hour);
  minute_.set_value(local.tm_min);
  second_.set_value(local.tm_sec);

  std::vector<std::string> clocks;
  for (const auto& entry : store_.list("xfce4-panel", "/plugins")) {
    if (entry.second.type == PropType::String && entry.second.s == "clock" &&
        entry.first.find('/', std::string("/plugins/plugin-").size()) == std::string::npos &&
        entry.first.compare(0, 16, "/plugins/plugin-") == 0) {
      clocks.push_back(entry.first);
    }
  }
  clock_property_.clear();
  hour24_.set_no_show_all(true);
  hour12_.set_no_show_all(true);
  hour24_.hide();
  hour12_.hide();
  if (clocks.size() == 1) {
    const std::string format =
        store_.get_string("xfce4-panel", clocks[0] + "/digital-time-format", "%R");
    const std::string shown = format.empty() ? "%R" : format;
    clock_seconds_ = clock_format_has_seconds(shown);
    const HourClock kind = classify_clock_format(shown);
    if (kind == HourClock::Unknown) {
      clock_note_->set_text(
          _("The panel clock uses a custom format, so the 12/24-hour choice is left out."));
      clock_note_->show();
    } else {
      clock_property_ = clocks[0] + "/digital-time-format";
      if (kind == HourClock::Hour12) {
        hour12_.set_active(true);
      } else {
        hour24_.set_active(true);
      }
      hour24_.set_no_show_all(false);
      hour12_.set_no_show_all(false);
      hour24_.show();
      hour12_.show();
      clock_note_->set_no_show_all(true);
      clock_note_->hide();
    }
  } else if (clocks.empty()) {
    clock_note_->set_text(_("The panel clock is left out because no XFCE panel clock plugin was found."));
    clock_note_->show();
  } else {
    clock_note_->set_text(_("More than one panel clock was found, so the 12/24-hour choice is left out."));
    clock_note_->show();
  }
}

void DateTimePage::apply_zone(const std::string& zone) {
  if (zone == current_zone()) {
    return;
  }
  const PrivResult result = session_.run({"set-timezone", zone});
  if (!result.ok) {
    tell(result.error);
    // Put the selection back on the zone that is really in use.
    shown_zone_.clear();
    show_zones();
  }
}

void DateTimePage::on_page_shown() {
  show_zones();
  load_clock();
  if (zone_now_ != nullptr) {
    zone_now_->set_text("Current time zone: " + current_zone());
  }
  // The page may have been built while another category was showing. Place
  // the selected zone once the list is on screen, unless a later visit is
  // restoring the user's own scroll position.
  if (!zone_placed_) {
    if (auto iter = zones_view_.get_selection()->get_selected()) {
      scroll_to_zone(iter);
    }
  }
  zones_idle_.disconnect();
  zones_idle_ = Glib::signal_idle().connect(sigc::track_obj(
      [this] {
        show_zones();
        if (!zone_placed_) {
          if (auto iter = zones_view_.get_selection()->get_selected()) {
            scroll_to_zone(iter);
          }
        }
        return false;
      },
      *this));
}

}  // namespace lcos
