// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include "pages/accessibility_page.hpp"
#include "pages/appearance_page.hpp"
#include "pages/bluetooth_page.hpp"
#include "pages/datetime_page.hpp"
#include "pages/desktop_page.hpp"
#include "pages/display_page.hpp"
#include "pages/keyboard_page.hpp"
#include "pages/language_page.hpp"
#include "pages/media_page.hpp"
#include "pages/mouse_page.hpp"
#include "pages/network_page.hpp"
#include "pages/notifications_page.hpp"
#include "pages/panel_page.hpp"
#include "pages/terminal_page.hpp"
#include "pages/printers_page.hpp"
#include "pages/overview_page.hpp"
#include "pages/power_page.hpp"
#include "pages/software_page.hpp"
#include "pages/sound_page.hpp"
#include "pages/startup_page.hpp"
#include "pages/users_page.hpp"
#include "pages/window_page.hpp"
#include "pages/window_tweaks_page.hpp"
#include "i18n.hpp"
#include "logic/host_info.hpp"
#include "logic/page_ids.hpp"
#include "logic/window_fit.hpp"
#include "ui_util.hpp"

#include <gdk/gdkkeysyms.h>

#include <algorithm>
#include <sigc++/adaptors/track_obj.h>
#include <utility>
#include <functional>
#include <gdk/gdkx.h>
#include <gdkmm/display.h>
#include <gdkmm/frameclock.h>
#include <gdkmm/general.h>
#include <gdkmm/pixbuf.h>
#include <glibmm/markup.h>
#include <glibmm/fileutils.h>
#include <glibmm/keyfile.h>
#include <glibmm/miscutils.h>
#include <glibmm/main.h>
#include <gtkmm/bin.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/separator.h>
#include <gtkmm/viewport.h>

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <iostream>
#include <vector>

namespace lcos {

namespace {

// An idle that cannot outlive the widget it works on: it is dropped when
// the widget is destroyed (review M1/L5).
template <typename F>
sigc::connection idle_for(Gtk::Widget& owner, F&& work) {
  return Glib::signal_idle().connect(sigc::track_obj(std::forward<F>(work), owner));
}

}  // namespace

namespace {

// Wide enough for "Window Manager Tweaks" on one line. The sidebar uses
// the short name "Removable Media" (TEST-PASS L1); the page keeps the long one.
constexpr int kSidebarWidth = 252;
constexpr int kSidebarMinWidth = 64;
constexpr int kWindowMinWidth = 760;
constexpr int kWindowMinHeight = 480;

// Gives the sidebar a fixed column. A normal box lets a wide page shrink
// that column until the names ellipsize.
class MainSplit : public Gtk::Box {
 public:
  MainSplit() : Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 0) {}

  void set_wide(bool wide) {
    if (wide_ == wide) {
      return;
    }
    wide_ = wide;
    queue_resize();
  }

 protected:
  void on_size_allocate(Gtk::Allocation& allocation) override {
    // Let the box record a non-negative gadget size, then pin the sidebar.
    Gtk::Box::on_size_allocate(allocation);
    const auto kids = get_children();
    if (kids.size() != 2) {
      return;
    }
    for (auto* kid : kids) {
      int minimum = 0;
      int natural = 0;
      kid->get_preferred_width(minimum, natural);
    }
    const int side_w = std::min(std::max(0, allocation.get_width()),
                                wide_ ? kSidebarWidth : kSidebarMinWidth);
    Gtk::Allocation side = allocation;
    side.set_width(side_w);
    Gtk::Allocation main = allocation;
    main.set_x(allocation.get_x() + side_w);
    main.set_width(std::max(0, allocation.get_width() - side_w));
    if (side.get_height() < 0) {
      side.set_height(0);
    }
    if (main.get_height() < 0) {
      main.set_height(0);
    }
    kids[0]->size_allocate(side);
    kids[1]->size_allocate(main);
  }

 private:
  bool wide_ = true;
};

// Minimum width is the icon rail. Natural width is the labelled sidebar.
// A size request of 220 would stop the window from shrinking back to 760.
class SideChrome : public Gtk::Box {
 public:
  SideChrome() : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0) {}

  void set_wide(bool wide) {
    if (wide_ == wide) {
      return;
    }
    wide_ = wide;
    queue_resize();
  }

 protected:
  void get_preferred_width_vfunc(int& minimum_width, int& natural_width) const override {
    // The labelled width is also the minimum. A smaller minimum lets a wide
    // page crush the names down to an ellipsis.
    minimum_width = wide_ ? kSidebarWidth : kSidebarMinWidth;
    natural_width = wide_ ? kSidebarWidth : kSidebarMinWidth;
  }

 private:
  bool wide_ = true;
};

std::string state_path() {
  return Glib::build_filename(Glib::get_user_config_dir(), "lcos-settings", "state.ini");
}

void reveal_scrolled_row(Gtk::ScrolledWindow& scroll, Gtk::Widget& row) {
  Gtk::Widget* origin = row.get_parent();
  while (origin != nullptr && origin->get_parent() != nullptr &&
         dynamic_cast<Gtk::Viewport*>(origin->get_parent()) == nullptr &&
         origin->get_parent() != &scroll) {
    origin = origin->get_parent();
  }
  if (origin == nullptr) {
    return;
  }
  int x = 0;
  int y = 0;
  if (!row.translate_coordinates(*origin, 0, 0, x, y)) {
    return;
  }
  auto adjustment = scroll.get_vadjustment();
  if (!adjustment) {
    return;
  }
  const int height = std::max(1, row.get_allocated_height());
  const double top = adjustment->get_value();
  const double page = adjustment->get_page_size();
  if (page <= 1) {
    return;
  }
  if (y < top) {
    adjustment->set_value(std::max(0.0, static_cast<double>(y)));
  } else if (static_cast<double>(y + height) > top + page) {
    adjustment->set_value(std::max(0.0, static_cast<double>(y + height) - page));
  }
}

bool animations_enabled() {
  gboolean enabled = TRUE;
  if (auto* settings = gtk_settings_get_default()) {
    g_object_get(settings, "gtk-enable-animations", &enabled, nullptr);
  }
  return enabled != FALSE;
}

// Source-tree hicolor icons, so a launch from the repo uses the shipped
// Console Panel artwork even when an older theme icon is already installed.
std::vector<Glib::RefPtr<Gdk::Pixbuf>> source_tree_app_icons() {
  const char* sizes[] = {"16", "22", "24", "32", "48", "64", "96", "128", "256", "512"};
  std::vector<Glib::RefPtr<Gdk::Pixbuf>> icons;
  for (const char* size : sizes) {
    const std::string path = std::string("data/icons/hicolor/") + size + "x" + size +
                             "/apps/org.lunduke.LcosSettings.png";
    if (!g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
      continue;
    }
    try {
      icons.push_back(Gdk::Pixbuf::create_from_file(path));
    } catch (const Glib::Error&) {
    }
  }
  return icons;
}

Glib::RefPtr<Gdk::Pixbuf> load_named_icon(const std::string& name, int size, int scale) {
  auto pixbuf = load_legacy_pixbuf(name, size * std::max(1, scale));
  if (pixbuf && scale > 1 &&
      (pixbuf->get_width() > size * scale + 2 || pixbuf->get_width() < size)) {
    pixbuf = pixbuf->scale_simple(size * scale, size * scale, Gdk::INTERP_HYPER);
  }
  return pixbuf;
}

}  // namespace

MainWindow::MainWindow(XfconfStore& store, const std::string& first_page)
    : store_(store),
      randr_(gdk_x11_display_get_xdisplay(gdk_display_get_default())),
      pointers_(gdk_x11_display_get_xdisplay(gdk_display_get_default())),
      infobar_reveal_(),
      infobar_revert_(_("_Revert"), true),
      infobar_apply_(_("A_pply"), true),
      ok_(_("_OK"), true),
      apply_(_("_Apply"), true),
      cancel_(_("_Cancel"), true) {
  set_title(_("LCOS Command Center"));
  // Height still changes. Width is locked in fit_to_screen so the section
  // list cannot be dragged off the side. Page dumps opt out so they can
  // still record more than one size.
  set_resizable(true);
  get_style_context()->add_class("lcos-app");
  set_icon_name("org.lunduke.LcosSettings");
  if (const auto icons = source_tree_app_icons(); !icons.empty()) {
    set_icon_list(icons);
  }

  // Overview is the usual first page and drives Appearance, Sound, and Users
  // from its quick settings, so those four are built now. Every other page is
  // built the first time it is opened (ensure_page). Building all 23 at start
  // was about a third of the start-up time and most of the memory.
  // Xorg -version and pci.ids for Overview, on a worker while pages are built.
  prefetch_host_facts();
  auto* appearance = Gtk::manage(new AppearancePage(store_));
  auto* sound = Gtk::manage(new SoundPage(store_, pulse_));
  auto* users = Gtk::manage(new UsersPage(privileged_, *this));
  auto* overview = Gtk::manage(new OverviewPage(
      *appearance, *sound, *users, pulse_, privileged_,
      [this](const std::string& id) { show_page(id); },
      [this](const std::string& id) { mark_page(id); }));
  auto built = [](SettingsPage* page) { return [page]() -> SettingsPage* { return page; }; };
  using P = SettingsPage*;

  nav_ = {
      {"overview", _("Overview"), "computer", "system version hostname memory processor graphics storage kernel uptime resolution xlibre quick settings dark style volume network bluetooth printer panel settings editor", "", PrivKind::Off, OverviewPage::kTitle, OverviewPage::kSummary,
       built(overview)},
      {"appearance", _("Appearance"), "preferences-desktop-theme", "style theme icons font size text bigger smaller dark light dpi antialias hinting toolbar scaling", "Look and Feel", PrivKind::Off, AppearancePage::kTitle, AppearancePage::kSummary,
       built(appearance)},
      {"desktop", _("Desktop"), "preferences-desktop-wallpaper", "wallpaper background picture image slideshow icons menus", "Look and Feel", PrivKind::Off, DesktopPage::kTitle, DesktopPage::kSummary,
       [this]() -> P { return Gtk::manage(new DesktopPage(store_, randr_)); }},
      {"window-manager", _("Window Manager"), "preferences-system-windows", "focus shortcuts title bar button layout theme placement", "Look and Feel", PrivKind::Off, WindowPage::kTitle, WindowPage::kSummary,
       [this]() -> P { return Gtk::manage(new WindowPage(store_, *this)); }},
      {"window-tweaks", _("Window Manager Tweaks"), "preferences-system", "compositor cycling focus accessibility zoom placement tweaks", "Look and Feel", PrivKind::Off, WindowTweaksPage::kTitle, WindowTweaksPage::kSummary,
       [this]() -> P { return Gtk::manage(new WindowTweaksPage(store_)); }},
      {"notifications", _("Notifications"), "preferences-system-notifications", "notify theme position log applications timeout per-application", "Look and Feel", PrivKind::Off, NotificationsPage::kTitle, NotificationsPage::kSummary,
       [this]() -> P { return Gtk::manage(new NotificationsPage(store_, *this)); }},
      {"panel", _("Panel"), "org.xfce.panel", "xfce panel position size autohide length opacity plugins", "Look and Feel", PrivKind::Off, PanelPage::kTitle, PanelPage::kSummary,
       [this]() -> P { return Gtk::manage(new PanelPage(store_)); }},
      {"terminal", _("Terminal"), "org.lunduke.LundukeTerminal", "lunduke terminal console shell crt retro monitor look profile effects glow scan lines curve bezel case animation font text size cursor blink history scrollback scroll bar menu bar paste bell amber green ibm dec vt220 commodore apple", "Look and Feel", PrivKind::Off, TerminalPage::kTitle, TerminalPage::kSummary,
       []() -> P { return Gtk::manage(new TerminalPage()); }},
      {"display", _("Display"), "preferences-desktop-display", "resolution refresh scale rotation mirror extend monitor primary reflection", "Hardware", PrivKind::Off, DisplayPage::kTitle, DisplayPage::kSummary,
       [this]() -> P { return Gtk::manage(new DisplayPage(store_, randr_, *this)); }},
      {"sound", _("Sound"), "audio-volume-high", "volume mute output input microphone profile stream recording meter", "Hardware", PrivKind::Off, SoundPage::kTitle, SoundPage::kSummary,
       built(sound)},
      {"printers", _("Printers"), "printer", "cups queue default pause test page jobs add options", "Hardware", PrivKind::Off, PrintersPage::kTitle, PrintersPage::kSummary,
       []() -> P { return Gtk::manage(new PrintersPage()); }},
      {"power", _("Power"), "battery", "battery sleep suspend hibernate lid blank brightness lock screensaver screen saver buttons display blanking", "Hardware", PrivKind::Off, PowerPage::kTitle, PowerPage::kSummary,
       [this]() -> P { return Gtk::manage(new PowerPage(store_, randr_)); }},
      {"keyboard", _("Keyboard"), "preferences-desktop-keyboard", "layout repeat shortcut model compose", "Hardware", PrivKind::Off, KeyboardPage::kTitle, KeyboardPage::kSummary,
       [this]() -> P { return Gtk::manage(new KeyboardPage(store_, *this)); }},
      {"mouse", _("Mouse"), "input-mouse", "pointer touchpad scrolling cursor speed double click double-click acceleration", "Hardware", PrivKind::Off, MousePage::kTitle, MousePage::kSummary,
       [this]() -> P { return Gtk::manage(new MousePage(store_, pointers_)); }},
      {"removable-media", _("Removable Media"), "drive-removable-media", "usb camera mount cd dvd printer tablet automount autorun multimedia input devices", "Hardware", PrivKind::Off, MediaPage::kTitle, MediaPage::kSummary,
       [this]() -> P { return Gtk::manage(new MediaPage(store_)); }},
      {"network", _("Network"), "network-wired", "wired wifi wi-fi wireless hidden network ssid enterprise vpn ipv4 ipv6 dhcp dns connection password networkmanager saved import", "Network", PrivKind::Off, NetworkPage::kTitle, NetworkPage::kSummary,
       []() -> P { return Gtk::manage(new NetworkPage()); }},
      {"bluetooth", _("Bluetooth"), "bluetooth", "adapter pair trust trusted discover bluez device names send files", "Network", PrivKind::Off, BluetoothPage::kTitle, BluetoothPage::kSummary,
       []() -> P { return Gtk::manage(new BluetoothPage()); }},
      {"date-time", _("Date and Time"), "appointment-soon", "clock timezone ntp calendar", "System", PrivKind::System, DateTimePage::kTitle, DateTimePage::kSummary,
       [this]() -> P { return Gtk::manage(new DateTimePage(store_, privileged_, *this)); }},
      {"language", _("Language"), "preferences-desktop-locale", "locale region format language", "System", PrivKind::Locale, LanguagePage::kTitle, LanguagePage::kSummary,
       [this]() -> P { return Gtk::manage(new LanguagePage(privileged_, *this)); }},
      {"users", _("Users"), "system-users", "account password autologin real name picture administrator", "System", PrivKind::Accounts, UsersPage::kTitle, UsersPage::kSummary,
       built(users)},
      {"startup", _("Startup"), "system-run", "autostart session login logout suspend hibernate switch user", "System", PrivKind::Off, StartupPage::kTitle, StartupPage::kSummary,
       [this]() -> P { return Gtk::manage(new StartupPage(store_, privileged_, *this)); }},
      {"default-software", _("Default Software"), "preferences-other", "browser mail terminal mime utilities", "System", PrivKind::Off, SoftwarePage::kTitle, SoftwarePage::kSummary,
       []() -> P { return Gtk::manage(new SoftwarePage()); }},
      {"accessibility", _("Accessibility"), "preferences-desktop-accessibility", "keyboard mouse assistive sticky keys slow keys bounce keys mouse keys", "System", PrivKind::Off, AccessibilityPage::kTitle, AccessibilityPage::kSummary,
       [this]() -> P { return Gtk::manage(new AccessibilityPage(store_)); }},
  };

  auto* root = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  add(*root);
  auto* body = Gtk::manage(new MainSplit());
  prepare_page_scroll(side_scroll_);
  side_scroll_.get_style_context()->remove_class("lcos-page");
  side_scroll_.set_overlay_scrolling(true);
  side_scroll_.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  side_scroll_.set_size_request(-1, -1);
  side_scroll_.set_min_content_width(kSidebarWidth);
  side_scroll_.set_hexpand(true);
  sidebar_.set_hexpand(true);
  sidebar_.get_style_context()->add_class("lcos-sidebar");
  sidebar_.set_selection_mode(Gtk::SELECTION_BROWSE);
  auto* side = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  side->set_hexpand(true);
  search_.get_style_context()->add_class("lcos-search");
  search_.set_placeholder_text(_("Search settings"));
  search_.set_hexpand(true);
  set_accessible_name(search_, "Search settings");
  auto* side_box = Gtk::manage(new SideChrome());
  side_box->get_style_context()->add_class("lcos-sidebar");
  side_box->pack_start(search_, Gtk::PACK_SHRINK);
  build_compact_search(*side_box);
  build_sidebar();
  side->pack_start(sidebar_, Gtk::PACK_EXPAND_WIDGET);
  if (search_empty_ != nullptr) {
    side->pack_start(*search_empty_, Gtk::PACK_SHRINK);
  }
  side_scroll_.add(*side);
  // The scroller and its viewport are not tab stops. The selected row is
  // the sidebar's only stop.
  side_scroll_.set_can_focus(false);
  if (auto* viewport = side_scroll_.get_child()) {
    viewport->set_can_focus(false);
  }
  side_scroll_.signal_map().connect([this] {
    side_scroll_.set_can_focus(false);
    if (auto* viewport = side_scroll_.get_child()) {
      viewport->set_can_focus(false);
    }
  });
  side_box->pack_start(side_scroll_, Gtk::PACK_EXPAND_WIDGET);
  side_box->set_halign(Gtk::ALIGN_START);
  side_box->set_valign(Gtk::ALIGN_FILL);
  side_box->set_hexpand(false);
  side_box->set_vexpand(true);
  side_chrome_ = side_box;
  body->pack_start(*side_box, Gtk::PACK_SHRINK);

  const int duration = animations_enabled() ? 180 : 0;
  // No crossfade. The header is updated in the same call as the page, and a
  // fade left the previous page's body under the new header.
  stack_.set_transition_type(Gtk::STACK_TRANSITION_TYPE_NONE);
  stack_.set_transition_duration(0);
  stack_.set_homogeneous(false);
  stack_.set_vexpand(true);
  // Every page has an empty placeholder in the stack from the start, so page
  // names, routes, and the stack order are the same as before; the page
  // replaces its placeholder when it is built.
  for (auto& item : nav_) {
    item.holder = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
    stack_.add(*item.holder, item.id);
  }
  for (const char* id : {"overview", "appearance", "sound", "users"}) {
    ensure_page(static_cast<std::size_t>(nav_index(id)));
  }

  auto* column = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  content_ = column;
  column->set_margin_top(24);
  column->set_margin_bottom(18);
  column->set_margin_start(24);
  column->set_margin_end(24);
  auto* head = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  head->set_margin_bottom(18);
  heading_icon_.set_pixel_size(48);
  heading_icon_.set_valign(Gtk::ALIGN_CENTER);
  auto* titles = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 3));
  heading_.set_halign(Gtk::ALIGN_START);
  heading_.get_style_context()->add_class("lcos-title");
  summary_.set_halign(Gtk::ALIGN_START);
  summary_.set_xalign(0);
  summary_.set_line_wrap(true);
  summary_.get_style_context()->add_class("lcos-subtitle");
  titles->pack_start(heading_, Gtk::PACK_SHRINK);
  titles->pack_start(summary_, Gtk::PACK_SHRINK);
  titles->set_hexpand(true);
  heading_.set_ellipsize(Pango::ELLIPSIZE_END);
  head->pack_start(heading_icon_, Gtk::PACK_SHRINK);
  head->pack_start(*titles, Gtk::PACK_EXPAND_WIDGET);
  head_action_.set_valign(Gtk::ALIGN_CENTER);
  head_action_.set_hexpand(false);
  head->pack_end(head_action_, Gtk::PACK_SHRINK);
  auto* rule = Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL));
  rule->get_style_context()->add_class("lcos-rule");
  auto* page_head = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  page_head->pack_start(*head, Gtk::PACK_SHRINK);
  page_head->pack_start(*rule, Gtk::PACK_SHRINK);
  page_head_ = page_head;
  column->pack_start(*page_head, Gtk::PACK_SHRINK);

  auto* bar = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  bar->get_style_context()->add_class("lcos-infobar");
  bar->set_margin_top(8);
  auto* bang = Gtk::manage(new Gtk::Label("!"));
  bang->get_style_context()->add_class("lcos-infobar-icon");
  auto* words = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
  auto* bar_title = Gtk::manage(new Gtk::Label(_("You have unsaved changes")));
  bar_title->set_halign(Gtk::ALIGN_START);
  bar_title->get_style_context()->add_class("lcos-strong");
  infobar_detail_.set_halign(Gtk::ALIGN_START);
  infobar_detail_.set_line_wrap(true);
  infobar_detail_.get_style_context()->add_class("lcos-infobar-detail");
  words->pack_start(*bar_title, Gtk::PACK_SHRINK);
  words->pack_start(infobar_detail_, Gtk::PACK_SHRINK);
  infobar_apply_.get_style_context()->add_class("lcos-primary");
  bar->pack_start(*bang, Gtk::PACK_SHRINK);
  bar->pack_start(*words, Gtk::PACK_EXPAND_WIDGET);
  bar->pack_start(infobar_revert_, Gtk::PACK_SHRINK);
  bar->pack_start(infobar_apply_, Gtk::PACK_SHRINK);
  infobar_reveal_.add(*bar);
  // The bar appears under the page, above the footer, without sliding:
  // the page keeps its place under the pointer on the first edit and
  // after Apply (TEST-PASS H6).
  (void)duration;
  infobar_reveal_.set_transition_type(Gtk::REVEALER_TRANSITION_TYPE_NONE);
  infobar_reveal_.set_transition_duration(0);
  infobar_reveal_.set_reveal_child(false);
  column->set_hexpand(true);
  column->set_halign(Gtk::ALIGN_FILL);
  // One gap under the page rule for every page, whether it starts with a
  // card or a section bar (Desktop used to sit 8 px lower than the rest).
  stack_.set_margin_top(kCardSpacing);
  column->pack_start(stack_, Gtk::PACK_EXPAND_WIDGET);
  column->pack_start(infobar_reveal_, Gtk::PACK_SHRINK);
  body->pack_start(*column, Gtk::PACK_EXPAND_WIDGET);
  root->pack_start(*body, Gtk::PACK_EXPAND_WIDGET);

  auto* footer = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  footer->get_style_context()->add_class("lcos-footer");
  status_.set_halign(Gtk::ALIGN_START);
  status_.set_valign(Gtk::ALIGN_CENTER);
  status_.set_hexpand(true);
  status_.set_ellipsize(Pango::ELLIPSIZE_END);
  status_.get_style_context()->add_class("lcos-faint");
  ok_.get_style_context()->add_class("lcos-primary");
  ok_.set_can_default(true);
  infobar_revert_.get_style_context()->add_class("lcos-action");
  infobar_apply_.get_style_context()->add_class("lcos-action");
  for (Gtk::Button* button : {&ok_, &apply_, &cancel_, &infobar_revert_, &infobar_apply_}) {
    button->set_size_request(86, 28);
    button->set_valign(Gtk::ALIGN_CENTER);
    button->get_style_context()->add_class("lcos-action");
  }
  footer->pack_start(status_, Gtk::PACK_EXPAND_WIDGET);
  footer->pack_start(cancel_, Gtk::PACK_SHRINK);
  footer->pack_start(apply_, Gtk::PACK_SHRINK);
  footer->pack_start(ok_, Gtk::PACK_SHRINK);
  set_default(ok_);
  root->pack_start(*footer, Gtk::PACK_SHRINK);

  search_.signal_search_changed().connect(sigc::mem_fun(*this, &MainWindow::apply_filter));
  search_.signal_activate().connect([this] {
    for (std::size_t i = 0; i < rows_.size() && i < nav_.size(); ++i) {
      if (rows_[i] != nullptr && rows_[i]->get_visible()) {
        show_page(search_target(i, search_.get_text()));
        return;
      }
    }
  });
  sidebar_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (row == nullptr || filtering_ || nav_depth_ > 0) {
      return;
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      if (rows_[i] == row) {
        select_nav(static_cast<int>(i));
        // Picked from search results: open the tab with the match.
        const std::string target = search_target(i, search_.get_text());
        const auto slash = target.find('/');
        if (slash != std::string::npos && current_index_ == static_cast<int>(i) && nav_[i].page != nullptr) {
          select_section(*nav_[i].page, target.substr(slash + 1));
        }
        break;
      }
    }
    // Showing the new page hides whatever was focused, and GTK then moves
    // focus onto the first control of that page. Put it back on the row,
    // including after a page that focuses itself from an idle.
    adopt_nav_focus(row, true);
    idle_for(*this, [this, row]() {
      if (sidebar_.get_selected_row() == row) {
        adopt_nav_focus(row, true);
      }
      return false;
    });
  });
  ok_.signal_clicked().connect(sigc::mem_fun(*this, &MainWindow::close_keep));
  apply_.signal_clicked().connect([this] { keep_changes(false); });
  cancel_.signal_clicked().connect(sigc::mem_fun(*this, &MainWindow::close_revert));
  infobar_apply_.signal_clicked().connect(sigc::mem_fun(*this, &MainWindow::infobar_apply));
  infobar_revert_.signal_clicked().connect(sigc::mem_fun(*this, &MainWindow::infobar_revert));
  store_.changed.connect([this] { update_apply(); });
  privileged_.changed.connect(sigc::mem_fun(*this, &MainWindow::update_apply));
  signal_size_allocate().connect([this](Gtk::Allocation& allocation) {
    const bool compact = allocation.get_width() > 0 && allocation.get_width() < 860;
    if (compact != compact_) {
      set_compact(compact);
    }
  });

  fit_to_screen();
  const std::string requested = first_page.substr(0, first_page.find('/'));
  const std::string initial = nav_index(requested) >= 0 ? requested : saved_page();
  int start = nav_index(initial.empty() ? "overview" : initial);
  if (start < 0) {
    start = 0;
  }
  ensure_page(static_cast<std::size_t>(start));
  show_all();
  // show_all reveals the labels hidden for a narrow screen. Apply that
  // choice again so the icon rail stays collapsed on the first map.
  if (compact_) {
    compact_ = false;
    set_compact(true);
  }
  set_default(ok_);
  if (auto* row = rows_[static_cast<std::size_t>(start)]) {
    sidebar_.select_row(*row);
    adopt_nav_focus(row, false);
  }
  select_nav(start);
  for (const auto& item : nav_) {
    if (item.page != nullptr) {
      uniquify_mnemonics(*item.page);
    }
  }
  // Pages built from now on get their mnemonics when they are built,
  // before their first on_page_shown, as every page but the first did.
  pages_ready_ = true;
  update_apply();
  load_icons();
  signal_realize().connect(sigc::mem_fun(*this, &MainWindow::load_icons));
  // Page switches no longer reload every icon, so follow the two things that
  // used to be picked up that way: a new text colour (Light and Dark) for the
  // search glyph, and a new icon theme for the sidebar.
  search_.signal_style_updated().connect([this] {
    if (search_icon_queued_) {
      return;
    }
    search_icon_queued_ = true;
    idle_for(*this, [this] {
      search_icon_queued_ = false;
      load_search_icon();
      return false;
    });
  });
  // The default icon theme outlives this window. The connection is dropped
  // in ~MainWindow (and tracked), so a theme change after the window is
  // deleted no longer runs load_icons() on freed memory (review M1).
  if (auto theme = Gtk::IconTheme::get_default()) {
    icon_theme_changed_ = theme->signal_changed().connect(sigc::track_obj(
        [this] {
          if (icon_idle_.connected()) {
            return;
          }
          icon_idle_ = idle_for(*this, [this] {
            load_icons();
            return false;
          });
        },
        *this));
  }
  property_scale_factor().signal_changed().connect([this] {
    load_icons();
    fit_to_screen();
  });
  idle_for(*this, [this]() {
    guard_scroll_tree(*this);
    queue_draw();
    // Scale is reliable after realize. Refit so a 1920×1200 screen at
    // scale 2 does not keep the 1100 px hints from the first call.
    fit_to_screen();
    // The first allocation can leave the list a row below Search, with
    // Overview half hidden. Start at the top, then keep the selection shown.
    if (auto adjustment = side_scroll_.get_vadjustment()) {
      adjustment->set_value(adjustment->get_lower());
    }
    if (auto* row = sidebar_.get_selected_row()) {
      reveal_scrolled_row(side_scroll_, *row);
    }
    return false;
  });
  // GTK 3 delivers Tab to whichever widget is focused, and that widget's
  // focus method often stays there. The snooper runs first for every key,
  // which is what makes Search, the sidebar, the page, and the footer one
  // chain. It is deprecated, and there is no GTK 3 replacement that sees
  // keys on child windows.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
  tab_snooper_ = gtk_key_snooper_install(
      [](GtkWidget*, GdkEventKey* event, gpointer data) -> gint {
        auto* window = static_cast<MainWindow*>(data);
        if (event == nullptr || window == nullptr || !window->is_active()) {
          return FALSE;
        }
        if (event->type != GDK_KEY_PRESS ||
            (event->keyval != GDK_KEY_Tab && event->keyval != GDK_KEY_ISO_Left_Tab &&
             event->keyval != GDK_KEY_KP_Tab)) {
          return FALSE;
        }
        const bool backward = event->keyval == GDK_KEY_ISO_Left_Tab ||
                              (event->state & GDK_SHIFT_MASK) != 0;
        return window->focus_next_stop(backward) ? TRUE : FALSE;
      },
      this);
#pragma GCC diagnostic pop
}

MainWindow::~MainWindow() {
  dump_timer_.disconnect();
  icon_theme_changed_.disconnect();
  icon_idle_.disconnect();
  if (fade_tick_ != 0 && content_ != nullptr) {
    content_->remove_tick_callback(fade_tick_);
    fade_tick_ = 0;
  }
  // Pages hold a reference to PrivSession. Finish or cancel any helper
  // before the page stack is destroyed so a locale-generation callback
  // cannot run against a LanguagePage that is already gone.
  if (privileged_.busy()) {
    privileged_.cancel();
    privileged_.wait_until_idle();
  }
  if (tab_snooper_ != 0) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    gtk_key_snooper_remove(tab_snooper_);
#pragma GCC diagnostic pop
    tab_snooper_ = 0;
  }
}

bool MainWindow::focus_next_stop(bool backward) {
  std::vector<Gtk::Widget*> stops;
  std::function<void(Gtk::Widget&)> walk = [&](Gtk::Widget& widget) {
    bool on_hidden_page = false;
    for (auto* node = &widget; node->get_parent() != nullptr; node = node->get_parent()) {
      if (auto* stack = dynamic_cast<Gtk::Stack*>(node->get_parent())) {
        if (stack->get_visible_child() != node) {
          on_hidden_page = true;
          break;
        }
      }
    }
    if (!on_hidden_page && widget.get_can_focus() && widget.get_visible() && widget.get_sensitive() &&
        widget.get_realized()) {
      stops.push_back(&widget);
    }
    if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
      std::vector<Gtk::Widget*> kids;
      container->foreach ([&](Gtk::Widget& child) { kids.push_back(&child); });
      // A grid's child list is the reverse of the order rows were added, so
      // Tab walked Panel from the bottom. Visit rows from top to bottom.
      if (GTK_IS_GRID(widget.gobj())) {
        auto attach = [](Gtk::Widget* child, const char* property) {
          GValue value = G_VALUE_INIT;
          g_value_init(&value, G_TYPE_INT);
          gtk_container_child_get_property(GTK_CONTAINER(child->get_parent()->gobj()), child->gobj(),
                                           property, &value);
          const int number = g_value_get_int(&value);
          g_value_unset(&value);
          return number;
        };
        std::sort(kids.begin(), kids.end(), [&](Gtk::Widget* a, Gtk::Widget* b) {
          const int a_top = attach(a, "top-attach");
          const int b_top = attach(b, "top-attach");
          if (a_top != b_top) {
            return a_top < b_top;
          }
          return attach(a, "left-attach") < attach(b, "left-attach");
        });
      }
      for (auto* kid : kids) {
        walk(*kid);
      }
    }
  };
  walk(*this);
  if (stops.empty()) {
    return false;
  }
  Gtk::Widget* focus = get_focus();
  int exact = -1;
  int ancestor_index = -1;
  for (int i = 0; i < static_cast<int>(stops.size()); ++i) {
    auto* stop = stops[static_cast<std::size_t>(i)];
    if (stop == focus) {
      exact = i;
      break;
    }
    for (auto* node = focus; node != nullptr; node = node->get_parent()) {
      if (node == stop) {
        // Keep the deepest stop. Parents are visited before their children.
        ancestor_index = i;
        break;
      }
    }
  }
  const int index = exact >= 0 ? exact : ancestor_index;
  int next = backward ? index - 1 : index + 1;
  if (index < 0) {
    next = backward ? static_cast<int>(stops.size()) - 1 : 0;
  }
  const int size = static_cast<int>(stops.size());
  next = (next + size) % size;
  auto holds_focus = [](Gtk::Widget* stop, Gtk::Widget* current) {
    for (auto* node = current; node != nullptr; node = node->get_parent()) {
      if (node == stop) {
        return true;
      }
    }
    return false;
  };
  for (int attempt = 0; attempt < size; ++attempt) {
    const int candidate = (next + (backward ? -attempt : attempt) + size) % size;
    auto* stop = stops[static_cast<std::size_t>(candidate)];
    stop->grab_focus();
    if (holds_focus(stop, get_focus()) && get_focus() != focus) {
      return true;
    }
  }
  return false;
}

void MainWindow::build_sidebar() {
  std::string section;
  for (const auto& item : nav_) {
    if (item.section != section) {
      section = item.section;
      if (!section.empty()) {
        auto* row = Gtk::manage(new Gtk::ListBoxRow());
        row->set_selectable(false);
        row->set_activatable(false);
        row->set_can_focus(false);
        row->set_size_request(-1, 22);
        row->get_style_context()->add_class("lcos-section");
        auto* label = Gtk::manage(new Gtk::Label());
        std::string small = section;
        for (char& c : small) {
          c = static_cast<char>(g_unichar_tolower(static_cast<gunichar>(static_cast<unsigned char>(c))));
        }
        label->set_markup("<span font_variant='smallcaps' weight='bold' letter_spacing='900'>" +
                          Glib::Markup::escape_text(small) + "</span>");
        label->get_style_context()->add_class("lcos-kicker");
        label->set_halign(Gtk::ALIGN_START);
        label->set_margin_start(10);
        label->set_margin_bottom(3);
        label->set_valign(Gtk::ALIGN_END);
        row->add(*label);
        sidebar_.append(*row);
        section_rows_.push_back(row);
      }
    }
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    row->get_style_context()->add_class("lcos-nav");
    // Only the selected row is a Tab stop. The others stay out of the chain
    // so Tab moves from Search to that one row and then into the page.
    row->set_can_focus(false);
    row->set_focus_on_click(true);
    set_accessible_name(*row, item.title);
    auto* line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 9));
    line->set_margin_top(0);
    line->set_margin_bottom(0);
    line->set_margin_start(8);
    line->set_margin_end(10);
    auto* image = Gtk::manage(new Gtk::Image());
    image->set_pixel_size(24);
    nav_images_.push_back(image);
    auto* label = Gtk::manage(new Gtk::Label(item.title));
    label->set_halign(Gtk::ALIGN_START);
    label->set_valign(Gtk::ALIGN_CENTER);
    label->set_hexpand(true);
    label->set_xalign(0);
    label->set_line_wrap(false);
    label->set_ellipsize(Pango::ELLIPSIZE_END);
    label->set_max_width_chars(32);
    row_labels_.push_back(label);
    auto* dot = Gtk::manage(new Gtk::Label("●"));
    dot->get_style_context()->add_class("lcos-dot");
    dot->set_no_show_all(true);
    row_dots_.push_back(dot);
    line->pack_start(*image, Gtk::PACK_SHRINK);
    line->pack_start(*label, Gtk::PACK_EXPAND_WIDGET);
    line->pack_end(*dot, Gtk::PACK_SHRINK);
    row->add(*line);
    const Glib::ustring tip = item.page_title;
    label->signal_size_allocate().connect([row, label, tip](Gtk::Allocation&) {
      bool ellipsized = false;
      if (auto layout = label->get_layout()) {
        ellipsized = layout->is_ellipsized();
      }
      row->set_has_tooltip(ellipsized);
      if (ellipsized) {
        row->set_tooltip_text(tip);
      }
    });
    row->signal_button_press_event().connect(
        [this, row](GdkEventButton*) {
          sidebar_.select_row(*row);
          adopt_nav_focus(row, true);
          return false;
        },
        false);
    row->signal_key_press_event().connect(
        [this](GdkEventKey* event) { return on_nav_key(event); }, false);
    sidebar_.append(*row);
    rows_.push_back(row);
  }
  // The list itself is not a Tab stop. The selected row is.
  sidebar_.set_can_focus(false);
  set_accessible_name(sidebar_, "Settings");
  sidebar_.signal_key_press_event().connect(
      [this](GdkEventKey* event) { return on_nav_key(event); }, false);
  search_.signal_key_press_event().connect([this](GdkEventKey* event) {
    if (event == nullptr || event->keyval != GDK_KEY_Tab ||
        (event->state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK)) != 0) {
      return false;
    }
    auto* row = sidebar_.get_selected_row();
    if (row == nullptr && !rows_.empty()) {
      row = rows_.front();
      sidebar_.select_row(*row);
    }
    adopt_nav_focus(row, true);
    return true;
  });
  search_empty_ = Gtk::manage(new Gtk::Label(_("No matching settings")));
  search_empty_->set_halign(Gtk::ALIGN_START);
  search_empty_->set_xalign(0);
  search_empty_->set_margin_top(8);
  search_empty_->set_margin_start(10);
  search_empty_->get_style_context()->add_class("lcos-faint");
  search_empty_->set_no_show_all(true);
  search_empty_->hide();
}

void MainWindow::adopt_nav_focus(Gtk::ListBoxRow* row, bool grab) {
  for (auto* candidate : rows_) {
    if (candidate != nullptr) {
      candidate->set_can_focus(candidate == row);
    }
  }
  sidebar_.set_can_focus(false);
  if (grab && row != nullptr) {
    row->grab_focus();
  }
}

bool MainWindow::on_nav_key(GdkEventKey* event) {
  if (event == nullptr) {
    return false;
  }
  const bool shift = (event->state & GDK_SHIFT_MASK) != 0;
  if (event->keyval == GDK_KEY_Tab || event->keyval == GDK_KEY_ISO_Left_Tab ||
      event->keyval == GDK_KEY_KP_Tab) {
    // The list would otherwise walk every row. Tab leaves the one sidebar
    // stop: Shift+Tab back to Search, Tab forward into the page.
    if (shift || event->keyval == GDK_KEY_ISO_Left_Tab) {
      search_.grab_focus();
      return true;
    }
    auto* selected = sidebar_.get_selected_row();
    for (auto* candidate : rows_) {
      if (candidate != nullptr) {
        candidate->set_can_focus(false);
      }
    }
    if (!stack_.child_focus(Gtk::DIR_TAB_FORWARD)) {
      ok_.grab_focus();
    }
    if (selected != nullptr) {
      selected->set_can_focus(true);
    }
    return true;
  }
  int delta = 0;
  if (event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up) {
    delta = -1;
  } else if (event->keyval == GDK_KEY_Down || event->keyval == GDK_KEY_KP_Down) {
    delta = 1;
  } else if (event->keyval == GDK_KEY_Home || event->keyval == GDK_KEY_KP_Home) {
    delta = -static_cast<int>(rows_.size());
  } else if (event->keyval == GDK_KEY_End || event->keyval == GDK_KEY_KP_End) {
    delta = static_cast<int>(rows_.size());
  } else if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter ||
             event->keyval == GDK_KEY_space) {
    return true;
  } else {
    return false;
  }
  if (rows_.empty()) {
    return true;
  }
  int index = current_index_ < 0 ? 0 : current_index_;
  int direction = delta < 0 ? -1 : 1;
  if (delta <= -static_cast<int>(rows_.size())) {
    // Home starts on the first row. Adding the direction first skipped it.
    index = 0;
    direction = 1;
  } else if (delta >= static_cast<int>(rows_.size())) {
    index = static_cast<int>(rows_.size()) - 1;
    direction = -1;
  } else {
    index = (index + delta + static_cast<int>(rows_.size())) % static_cast<int>(rows_.size());
  }
  for (int step = 0; step < static_cast<int>(rows_.size()); ++step) {
    auto* candidate = rows_[static_cast<std::size_t>(index)];
    if (candidate != nullptr && candidate->get_visible() && candidate->get_selectable()) {
      sidebar_.select_row(*candidate);
      reveal_scrolled_row(side_scroll_, *candidate);
      adopt_nav_focus(candidate, true);
      break;
    }
    index = (index + direction + static_cast<int>(rows_.size())) % static_cast<int>(rows_.size());
  }
  return true;
}

void MainWindow::load_icons() {
  rescan_custom_icon_themes();
  const int scale = std::max(1, get_scale_factor());
  for (std::size_t i = 0; i < nav_images_.size() && i < nav_.size(); ++i) {
    if (auto pixbuf = load_named_icon(nav_[i].icon, 24, scale)) {
      nav_images_[i]->set(Gdk::Cairo::create_surface_from_pixbuf(pixbuf, scale));
    } else {
      nav_images_[i]->clear();
    }
  }
  load_search_icon();
  load_heading_icon();
}

// The search glyph is recoloured to the theme's text colour, so it is redone
// when the style changes (Light and Dark) as well as at realize and scale.
void MainWindow::load_search_icon() {
  const int scale = std::max(1, get_scale_factor());
  if (auto find = load_named_icon("edit-find", 16, scale)) {
    auto pix = find->copy();
    Gdk::RGBA ink;
    ink.set_rgba(0.12, 0.12, 0.14, 1);
    if (auto style = search_.get_style_context()) {
      style->lookup_color("theme_fg_color", ink);
    }
    if (pix && pix->get_n_channels() >= 3) {
      const bool alpha = pix->get_has_alpha() && pix->get_n_channels() == 4;
      guint8* pixels = pix->get_pixels();
      const int stride = pix->get_rowstride();
      const int channels = pix->get_n_channels();
      const guint8 red = static_cast<guint8>(ink.get_red() * 255.0);
      const guint8 green = static_cast<guint8>(ink.get_green() * 255.0);
      const guint8 blue = static_cast<guint8>(ink.get_blue() * 255.0);
      for (int y = 0; y < pix->get_height(); ++y) {
        guint8* row = pixels + y * stride;
        for (int x = 0; x < pix->get_width(); ++x) {
          guint8* p = row + x * channels;
          const int coverage = alpha ? p[3] : 255;
          const int lum = (static_cast<int>(p[0]) + p[1] + p[2]) / 3;
          if (coverage > 24 && lum < 160) {
            p[0] = red;
            p[1] = green;
            p[2] = blue;
            if (alpha) {
              p[3] = static_cast<guint8>(std::max(coverage, 180));
            }
          } else if (alpha && lum >= 160) {
            p[3] = 0;
          }
        }
      }
      search_.set_icon_from_pixbuf(pix, Gtk::ENTRY_ICON_PRIMARY);
    } else {
      search_.set_icon_from_pixbuf(find, Gtk::ENTRY_ICON_PRIMARY);
    }
  }
}

// Only the header icon changes on a page switch. Reloading all 23 sidebar
// icons there cost a theme lookup per row on every click.
void MainWindow::load_heading_icon() {
  const int scale = std::max(1, get_scale_factor());
  if (current_index_ >= 0 && current_index_ < static_cast<int>(nav_.size())) {
    if (auto pixbuf = load_named_icon(nav_[static_cast<std::size_t>(current_index_)].icon, 48, scale)) {
      heading_icon_.set(Gdk::Cairo::create_surface_from_pixbuf(pixbuf, scale));
    } else {
      heading_icon_.clear();
    }
  }
}

int MainWindow::nav_index(const std::string& id) const {
  for (std::size_t i = 0; i < nav_.size(); ++i) {
    if (nav_[i].id == id) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void MainWindow::show_connection(const std::string& uuid) {
  const int index = nav_index("network");
  if (index < 0) {
    return;
  }
  if (auto* network = dynamic_cast<NetworkPage*>(ensure_page(static_cast<std::size_t>(index)))) {
    network->select_connection(uuid);
  }
}

SettingsPage* MainWindow::ensure_page(std::size_t index) {
  if (index >= nav_.size()) {
    return nullptr;
  }
  auto& item = nav_[index];
  if (item.page != nullptr) {
    return item.page;
  }
  item.page = item.make();
  item.make = nullptr;
  // The page takes its placeholder's name and place in the stack, so the
  // stack holds the pages themselves, as it always did. A placeholder is
  // never the visible child here: select_nav builds before switching.
  int position = 0;
  gtk_container_child_get(GTK_CONTAINER(stack_.gobj()), GTK_WIDGET(item.holder->gobj()), "position",
                          &position, nullptr);
  stack_.remove(*item.holder);
  stack_.add(*item.page, item.id);
  gtk_container_child_set(GTK_CONTAINER(stack_.gobj()), GTK_WIDGET(item.page->gobj()), "position",
                          position, nullptr);
  item.holder = item.page;
  item.page->pending_changed.connect(sigc::mem_fun(*this, &MainWindow::update_apply));
  if (pages_ready_) {
    item.page->show_all();
    uniquify_mnemonics(*item.page);
    guard_scroll_tree(*item.page);
  }
  return item.page;
}

bool MainWindow::page_built(const std::string& id) const {
  const int index = nav_index(id);
  return index >= 0 && nav_[static_cast<std::size_t>(index)].page != nullptr;
}

void MainWindow::show_page(const std::string& id) {
  std::string page = id;
  std::string section;
  const auto slash = id.find('/');
  if (slash != std::string::npos) {
    page = id.substr(0, slash);
    section = id.substr(slash + 1);
  }
  const int index = nav_index(page);
  if (index < 0) {
    // TEST-PASS L9: say so instead of silently showing another page.
    if (!page.empty()) {
      g_message("Unknown page \"%s\"; see lcos-settings --list-pages.", page.c_str());
    }
    return;
  }
  if (nav_depth_ > 0) {
    queued_page_ = index;
    queued_section_ = section;
    return;
  }
  if (auto* row = rows_[static_cast<std::size_t>(index)]) {
    sidebar_.select_row(*row);
    // TEST-PASS L7: the focus moves with the selection, so the old focus
    // row does not stay drawn as a second highlighted row.
    bool sidebar_focus = false;
    if (auto* focus = get_focus()) {
      for (auto* candidate : rows_) {
        sidebar_focus = sidebar_focus || candidate == focus;
      }
    }
    adopt_nav_focus(row, sidebar_focus);
  }
  select_nav(index);
  if (!section.empty()) {
    select_section(*nav_[static_cast<std::size_t>(index)].page, section);
  }
  // A page that is still inside on_page_shown (locale listing, a nested
  // polkit loop) can put the previous page back. Apply the request again
  // once that handler has returned.
  idle_for(*this, [this, index, section] {
    if (index < 0 || index >= static_cast<int>(nav_.size())) {
      return false;
    }
    const bool showing = current_index_ == index &&
                         stack_.get_visible_child() == nav_[static_cast<std::size_t>(index)].holder;
    const bool row_ok = rows_[static_cast<std::size_t>(index)] == nullptr ||
                        sidebar_.get_selected_row() == rows_[static_cast<std::size_t>(index)];
    if (showing && row_ok) {
      if (!section.empty()) {
        select_section(*nav_[static_cast<std::size_t>(index)].page, section);
      }
      return false;
    }
    if (auto* row = rows_[static_cast<std::size_t>(index)]) {
      sidebar_.select_row(*row);
    }
    const int saved = current_index_;
    current_index_ = -1;
    select_nav(index);
    if (current_index_ < 0) {
      current_index_ = saved;
    }
    if (!section.empty()) {
      select_section(*nav_[static_cast<std::size_t>(index)].page, section);
    }
    return false;
  });
}

void MainWindow::mark_page(const std::string& id) {
  if (!id.empty()) {
    dirty_ids_.insert(id);
  }
  update_apply();
}

void MainWindow::select_nav(int index) {
  if (index < 0 || index >= static_cast<int>(nav_.size())) {
    return;
  }
  if (nav_depth_ > 0) {
    return;
  }
  ++nav_depth_;
  if (current_index_ == index && stack_.get_visible_child() == nav_[static_cast<std::size_t>(index)].holder) {
    store_.set_edit_page(nav_[static_cast<std::size_t>(index)].id);
    update_apply();
  } else {
  current_index_ = index;
  auto& item = nav_[static_cast<std::size_t>(index)];
  ensure_page(static_cast<std::size_t>(index));
  store_.set_edit_page(item.id);
  stack_.set_visible_child(*item.holder);
  item.page->queue_draw();
  const bool overview = item.id == "overview";
  heading_.set_text(overview ? "" : item.page->title());
  summary_.set_text(overview ? "" : item.page->summary());
  heading_.set_visible(!overview);
  summary_.set_visible(!overview && !item.page->summary().empty());
  heading_icon_.set_visible(!overview);
  if (page_head_ != nullptr) {
    page_head_->set_visible(!overview);
  }
  for (auto* child : head_action_.get_children()) {
    head_action_.remove(*child);
  }
  if (auto* action = item.page->header_action()) {
    head_action_.pack_start(*action, Gtk::PACK_SHRINK);
    action->show_all();
  }
  load_heading_icon();
  item.page->on_page_shown();
  item.page->align_labels();
  normalize_card_spacing(*item.page);
  guard_scroll_tree(*item.page);
  if (!suppress_save_ && dump_dir_.empty()) {
    remember_page(item.id);
  }
  update_apply();
  start_page_fade();
  }
  --nav_depth_;
  if (queued_page_ >= 0) {
    const int next = queued_page_;
    const std::string section = queued_section_;
    queued_page_ = -1;
    queued_section_.clear();
    const std::string id =
        nav_[static_cast<std::size_t>(next)].id + (section.empty() ? std::string() : "/" + section);
    show_page(id);
  }
}


// The new page and its header fade in together over 160 ms, from 35%
// opacity, so a switch reads as one quick change. The whole content column
// fades, header included: a stack crossfade left the old page under the new
// header. Nothing animates when gtk-enable-animations is off, before the
// window is on screen, or while pages are being dumped.
void MainWindow::start_page_fade() {
  constexpr double kFadeFrom = 0.35;
  if (content_ == nullptr) {
    return;
  }
  if (!animations_enabled() || !dump_dir_.empty() || !content_->get_mapped()) {
    if (fade_tick_ != 0) {
      content_->remove_tick_callback(fade_tick_);
      fade_tick_ = 0;
    }
    content_->set_opacity(1.0);
    return;
  }
  // Holding an arrow key down the sidebar keeps the fade that is running
  // rather than dimming the column again on every row.
  if (fade_tick_ != 0) {
    return;
  }
  fade_start_ = 0;
  content_->set_opacity(kFadeFrom);
  fade_tick_ = content_->add_tick_callback([this](const Glib::RefPtr<Gdk::FrameClock>& clock) {
    constexpr double kFadeMs = 160.0;
    const gint64 now = clock->get_frame_time();
    if (fade_start_ == 0) {
      fade_start_ = now;
    }
    const double t = static_cast<double>(now - fade_start_) / (kFadeMs * 1000.0);
    if (t >= 1.0 || !animations_enabled()) {
      content_->set_opacity(1.0);
      fade_tick_ = 0;
      return false;
    }
    const double eased = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
    content_->set_opacity(kFadeFrom + (1.0 - kFadeFrom) * eased);
    return true;
  });
}

double MainWindow::content_opacity() const {
  return content_ != nullptr ? content_->get_opacity() : 1.0;
}

void MainWindow::apply_filter() {
  const Glib::ustring query = search_.get_text().lowercase();
  filtering_ = true;
  std::string section;
  Gtk::ListBoxRow* section_row = nullptr;
  bool section_visible = false;
  std::size_t section_slot = 0;
  auto flush = [&]() {
    if (section_row != nullptr) {
      section_row->set_visible(section_visible && !compact_);
    }
  };
  for (std::size_t i = 0; i < nav_.size(); ++i) {
    if (nav_[i].section != section) {
      flush();
      section = nav_[i].section;
      section_row = section.empty() || section_slot >= section_rows_.size()
                        ? nullptr
                        : section_rows_[section_slot++];
      section_visible = false;
    }
    const bool match = nav_matches(i, query);
    rows_[i]->set_visible(match);
    if (match) {
      section_visible = true;
    }
  }
  flush();
  filtering_ = false;
  if (search_empty_ != nullptr) {
    bool any = query.empty();
    if (!any) {
      for (auto* row : rows_) {
        if (row != nullptr && row->get_visible()) {
          any = true;
          break;
        }
      }
    }
    search_empty_->set_visible(!query.empty() && !any);
  }
}

std::string MainWindow::search_target(std::size_t i, const Glib::ustring& text) const {
  if (i >= nav_.size()) {
    return {};
  }
  const std::string section = search_section(nav_[i].id, text.lowercase().raw());
  return section.empty() ? nav_[i].id : nav_[i].id + "/" + section;
}

bool MainWindow::nav_matches(std::size_t i, const Glib::ustring& query) const {
  if (i >= nav_.size()) {
    return false;
  }
  Glib::ustring hay = Glib::ustring(nav_[i].title + " " + nav_[i].page_title + " " +
                                    nav_[i].page_summary + " " + nav_[i].keywords)
                          .lowercase();
  // Every word of the query must appear, in any order (TEST-PASS M9).
  return search_query_matches(hay.raw(), query.raw());
}

void MainWindow::build_compact_search(Gtk::Box& side_box) {
  compact_search_ = Gtk::manage(new Gtk::MenuButton());
  auto* icon = Gtk::manage(new Gtk::Image());
  icon->set_from_icon_name("edit-find", Gtk::ICON_SIZE_BUTTON);
  compact_search_->set_image(*icon);
  compact_search_->set_halign(Gtk::ALIGN_CENTER);
  compact_search_->set_margin_top(4);
  compact_search_->set_margin_bottom(4);
  compact_search_->set_tooltip_text(_("Search settings"));
  set_accessible_name(*compact_search_, "Search settings");
  compact_search_->set_no_show_all(true);
  compact_search_->hide();
  auto* popover = Gtk::manage(new Gtk::Popover(*compact_search_));
  popover->set_position(Gtk::POS_RIGHT);
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  box->set_border_width(8);
  compact_entry_ = Gtk::manage(new Gtk::SearchEntry());
  compact_entry_->set_placeholder_text(_("Search settings"));
  compact_entry_->set_width_chars(22);
  set_accessible_name(*compact_entry_, "Search settings");
  compact_results_ = Gtk::manage(new Gtk::ListBox());
  compact_results_->set_selection_mode(Gtk::SELECTION_SINGLE);
  compact_results_->set_activate_on_single_click(true);
  box->pack_start(*compact_entry_, Gtk::PACK_SHRINK);
  box->pack_start(*compact_results_, Gtk::PACK_SHRINK);
  box->show_all();
  popover->add(*box);
  compact_search_->set_popover(*popover);
  compact_entry_->signal_search_changed().connect(sigc::mem_fun(*this, &MainWindow::fill_compact_results));
  auto open_row = [this, popover](Gtk::ListBoxRow* row) {
    if (row == nullptr) {
      return;
    }
    const int slot = row->get_index();
    if (slot < 0 || slot >= static_cast<int>(compact_index_.size())) {
      return;
    }
    const std::string id = search_target(static_cast<std::size_t>(compact_index_[static_cast<std::size_t>(slot)]),
                                         compact_entry_->get_text());
    popover->popdown();
    show_page(id);
  };
  compact_results_->signal_row_activated().connect(open_row);
  compact_entry_->signal_activate().connect([this, open_row] {
    open_row(compact_results_->get_row_at_index(0));
  });
  popover->signal_show().connect([this] {
    compact_entry_->set_text("");
    fill_compact_results();
    compact_entry_->grab_focus();
  });
  side_box.pack_start(*compact_search_, Gtk::PACK_SHRINK);
}

void MainWindow::fill_compact_results() {
  if (compact_results_ == nullptr || compact_entry_ == nullptr) {
    return;
  }
  for (auto* child : compact_results_->get_children()) {
    compact_results_->remove(*child);
    delete child;
  }
  compact_index_.clear();
  const Glib::ustring query = compact_entry_->get_text().lowercase();
  for (std::size_t i = 0; i < nav_.size(); ++i) {
    if (query.empty() || !nav_matches(i, query)) {
      continue;
    }
    auto* label = Gtk::manage(new Gtk::Label(nav_[i].title));
    label->set_xalign(0);
    label->set_margin_start(6);
    label->set_margin_end(6);
    label->set_margin_top(3);
    label->set_margin_bottom(3);
    compact_results_->append(*label);
    compact_index_.push_back(static_cast<int>(i));
  }
  if (!query.empty() && compact_index_.empty()) {
    auto* none = Gtk::manage(new Gtk::Label(_("No matching settings")));
    none->get_style_context()->add_class("lcos-faint");
    compact_results_->append(*none);
    if (auto* row = compact_results_->get_row_at_index(0)) {
      row->set_activatable(false);
      row->set_selectable(false);
    }
  }
  compact_results_->show_all();
}

void MainWindow::set_compact(bool compact) {
  compact_ = compact;
  side_scroll_.set_size_request(-1, -1);
  side_scroll_.set_min_content_width(compact ? kSidebarMinWidth : kSidebarWidth);
  if (auto* chrome = dynamic_cast<SideChrome*>(side_chrome_)) {
    chrome->set_wide(!compact);
  }
  if (side_chrome_ != nullptr) {
    if (auto* split = dynamic_cast<MainSplit*>(side_chrome_->get_parent())) {
      split->set_wide(!compact);
    }
  }
  for (auto* label : row_labels_) {
    label->set_visible(!compact);
  }
  for (auto* row : section_rows_) {
    row->set_visible(!compact);
  }
  search_.set_visible(!compact);
  if (compact_search_ != nullptr) {
    compact_search_->set_visible(compact);
  }
  if (!compact) {
    apply_filter();
  }
}

void MainWindow::fit_to_screen() {
  auto screen = get_screen();
  if (!screen) {
    screen = Gdk::Screen::get_default();
  }
  int reported_w = 1920;
  int reported_h = 1200;
  if (screen) {
    const Gdk::Rectangle work = screen->get_monitor_workarea(screen->get_primary_monitor());
    if (work.get_width() > 0 && work.get_height() > 0) {
      reported_w = work.get_width();
      reported_h = work.get_height();
    }
  }
  int scale = std::max(1, get_scale_factor());
  if (scale <= 1) {
    if (const char* env = g_getenv("GDK_SCALE")) {
      scale = std::max(1, std::atoi(env));
    }
  }
  const ScreenFit fit = fit_command_center(reported_w, reported_h, scale);
  int work_h = reported_h;
  if (scale > 1 && work_h >= 1600 && work_h / scale >= 240) {
    work_h /= scale;
  }
  const bool dump = g_getenv("LCOS_SETTINGS_DUMP_PAGES") != nullptr;
  Gdk::Geometry hints;
  hints.min_width = dump ? std::min(kWindowMinWidth, fit.width) : fit.width;
  hints.max_width = dump ? 8192 : fit.width;
  hints.min_height = std::min(kWindowMinHeight, fit.height);
  hints.max_height = std::max(fit.height, std::max(kWindowMinHeight, work_h - kFrameAllowance));
  set_geometry_hints(*this, hints, Gdk::HINT_MIN_SIZE | Gdk::HINT_MAX_SIZE);
  set_default_size(fit.width, fit.height);
  // Centered, so a window that fits the work area is shown inside it.
  if (!get_realized()) {
    set_position(Gtk::WIN_POS_CENTER);
  }
  if (get_realized()) {
    resize(fit.width, fit.height);
  }
  if (fit.compact != compact_) {
    set_compact(fit.compact);
  }
}

std::string MainWindow::saved_page() const {
  Glib::KeyFile keys;
  try {
    if (!keys.load_from_file(state_path())) {
      return {};
    }
    return keys.get_string("window", "last-page");
  } catch (const Glib::Error&) {
    return {};
  }
}

void MainWindow::remember_page(const std::string& id) {
  if (id.empty()) {
    return;
  }
  const std::string path = state_path();
  const std::string dir = Glib::path_get_dirname(path);
  g_mkdir_with_parents(dir.c_str(), 0700);
  Glib::KeyFile keys;
  try {
    keys.load_from_file(path);
  } catch (const Glib::Error&) {
  }
  keys.set_string("window", "last-page", id);
  try {
    Glib::file_set_contents(path, keys.to_data());
  } catch (const Glib::Error&) {
  }
}

bool MainWindow::page_privileged(const NavItem& item) const {
  if (item.id == "overview") {
    return privileged_.action_open("set-hostname");
  }
  if (item.id == "date-time") {
    return privileged_.action_open("set-timezone") || privileged_.action_open("set-time") ||
           privileged_.action_open("set-ntp");
  }
  if (item.priv == PrivKind::Accounts) {
    return privileged_.accounts_dirty();
  }
  if (item.priv == PrivKind::Locale) {
    return privileged_.locale_dirty();
  }
  return false;
}

void MainWindow::sync_dirty_from_store() {
  dirty_ids_.clear();
  for (const auto& id : store_.dirty_pages()) {
    if (!id.empty() && id != "overview") {
      dirty_ids_.insert(id);
    }
  }
}

int MainWindow::pending_total() const {
  int count = store_.change_count() + privileged_.open_action_count();
  for (const auto& item : nav_) {
    if (item.page != nullptr) {
      count += item.page->unsaved_count();
    }
  }
  return count;
}

MainWindow::CloseChoice MainWindow::confirm_close() {
  const int count = pending_total();
  if (count <= 0) {
    return CloseChoice::Discard;
  }
  // Plural forms come from the catalogue, not string concatenation.
  gchar* counted = g_strdup_printf(ngettext("Discard %d change?", "Discard %d changes?", count), count);
  const std::string title = counted;
  g_free(counted);
  Gtk::MessageDialog dialog(*this, title, false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
  dialog.set_title(_("LCOS Command Center"));
  dialog.set_secondary_text(
      _("Keep editing returns to this window. Discard puts the changes back. Apply and close keeps them."));
  dialog.add_button(_("Keep editing"), Gtk::RESPONSE_CANCEL);
  dialog.add_button(_("Discard"), Gtk::RESPONSE_REJECT);
  dialog.add_button(_("Apply and close"), Gtk::RESPONSE_OK);
  dialog.set_default_response(Gtk::RESPONSE_CANCEL);
  const int response = dialog.run();
  if (response == Gtk::RESPONSE_OK) {
    return CloseChoice::Apply;
  }
  if (response == Gtk::RESPONSE_REJECT) {
    return CloseChoice::Discard;
  }
  return CloseChoice::Stay;
}

bool MainWindow::on_key_press_event(GdkEventKey* event) {
  const bool control = event != nullptr && (event->state & GDK_CONTROL_MASK) != 0;
  if (control && (event->keyval == GDK_KEY_f || event->keyval == GDK_KEY_F)) {
    if (search_.get_visible()) {
      search_.grab_focus();
      return true;
    }
  }
  // The first Escape clears a search; only then does Escape close the
  // window (TEST-PASS M10).
  if (event != nullptr && event->keyval == GDK_KEY_Escape && !control) {
    if (search_.get_visible() && search_.get_text_length() > 0) {
      search_.set_text("");
      return true;
    }
    close_revert();
    return true;
  }
  return Gtk::ApplicationWindow::on_key_press_event(event);
}

bool MainWindow::page_marked(const NavItem& item) const {
  return dirty_ids_.count(item.id) != 0 && store_.session_dirty();
}

void MainWindow::update_apply() {
  sync_dirty_from_store();
  int count = 0;
  bool any_local = false;
  for (std::size_t i = 0; i < nav_.size(); ++i) {
    const int local = nav_[i].page != nullptr ? nav_[i].page->unsaved_count() : 0;
    const bool marked = page_marked(nav_[i]);
    const bool priv = page_privileged(nav_[i]);
    if (local > 0) {
      count += local;
      any_local = true;
    } else if (marked || priv) {
      ++count;
    }
    if (i < row_dots_.size()) {
      row_dots_[i]->set_visible(local > 0 || marked || priv);
    }
  }
  if (privileged_.dirty() && !any_local) {
    bool counted = false;
    for (const auto& item : nav_) {
      if (page_privileged(item)) {
        counted = true;
        break;
      }
    }
    if (!counted) {
      ++count;
    }
  }
  const std::string page_id =
      current_index_ >= 0 ? std::string(nav_[static_cast<std::size_t>(current_index_)].id) : std::string();
  const bool overview = page_id == "overview";
  const int changes = pending_total();
  status_.set_text(visit_status_text(changes, overview, page_is_live(page_id)));
  status_.get_style_context()->add_class("lcos-faint");
  if (footer_close_only(changes, page_id)) {
    ok_.hide();
    apply_.hide();
    cancel_.set_label(_("_Close"));
  } else {
    ok_.show();
    apply_.show();
    cancel_.set_label(_("_Cancel"));
  }
  bool pending = privileged_.dirty() || store_.session_dirty() || count > 0;
  for (const auto& item : nav_) {
    pending = pending || (item.page != nullptr && item.page->has_pending());
  }
  apply_.set_sensitive(pending);
  if (!store_.available() && count <= 0 && !overview) {
    status_.set_text(_("Settings service is not available. Changes cannot be saved."));
  }
  // Terminal writes its own file, not xfconf, so its sentence stands.
  if (changes <= 0 && !live_page_status(page_id).empty()) {
    status_.set_text(live_page_status(page_id));
  }

  std::string detail;
  bool can_revert = false;
  bool can_apply = false;
  if (current_index_ >= 0 && nav_[static_cast<std::size_t>(current_index_)].page != nullptr) {
    auto* page = nav_[static_cast<std::size_t>(current_index_)].page;
    detail = page->pending_detail();
    can_revert = page->has_pending();
    can_apply = page->has_pending();
    if (detail.empty() && page_marked(nav_[static_cast<std::size_t>(current_index_)])) {
      detail = "Cancel restores changes. OK and Apply keep them.";
      can_apply = true;
      can_revert = true;
    } else if (detail.empty() && page_privileged(nav_[static_cast<std::size_t>(current_index_)])) {
      detail = "Cancel restores changes. OK and Apply keep them.";
      can_apply = true;
      can_revert = true;
    }
  }
  infobar_detail_.set_text(detail);
  infobar_reveal_.set_reveal_child(!detail.empty());
  infobar_revert_.set_sensitive(can_revert);
  infobar_apply_.set_sensitive(can_apply || page_marked(current_index_ >= 0 ? nav_[static_cast<std::size_t>(current_index_)] : nav_.front()));
}

void MainWindow::infobar_revert() {
  if (current_index_ < 0) {
    return;
  }
  auto& item = nav_[static_cast<std::size_t>(current_index_)];
  if (item.page == nullptr) {
    return;
  }
  item.page->discard_pending();
  if (store_.page_dirty(item.id)) {
    store_.revert_page(item.id);
  }
  item.page->reload_from_store();
  dirty_ids_.erase(item.id);
  update_apply();
}

void MainWindow::infobar_apply() {
  if (current_index_ < 0) {
    return;
  }
  auto& item = nav_[static_cast<std::size_t>(current_index_)];
  if (item.page != nullptr && item.page->has_pending() && !item.page->commit_pending()) {
    update_apply();
    return;
  }
  if (store_.page_dirty(item.id)) {
    store_.drop_page(item.id);
  }
  dirty_ids_.erase(item.id);
  update_apply();
}

void MainWindow::tell(const std::string& message) {
  std::string primary = message;
  std::string secondary;
  const auto nl = message.find('\n');
  if (nl != std::string::npos) {
    primary = message.substr(0, nl);
    secondary = message.substr(nl + 1);
  }
  Gtk::MessageDialog dialog(*this, primary, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
  if (!secondary.empty()) {
    dialog.set_secondary_text(secondary);
  }
  dialog.run();
}

void MainWindow::keep_changes(bool close) {
  if (closing_) {
    return;
  }
  for (const auto& item : nav_) {
    if (item.page != nullptr && item.page->has_pending() && !item.page->commit_pending()) {
      update_apply();
      return;
    }
  }
  if (privileged_.busy()) {
    privileged_.wait_until_idle();
  }
  const PrivResult kept = close ? privileged_.commit() : privileged_.checkpoint();
  if (!kept.ok) {
    tell(kept.error.empty() ? "The privileged changes could not be kept." : kept.error);
    update_apply();
    return;
  }
  store_.drop_originals();
  dirty_ids_.clear();
  if (close) {
    closing_ = true;
    hide();
    return;
  }
  update_apply();
}

void MainWindow::close_keep() { keep_changes(true); }

void MainWindow::close_revert() {
  if (closing_) {
    return;
  }
  const CloseChoice choice = confirm_close();
  if (choice == CloseChoice::Stay) {
    return;
  }
  if (choice == CloseChoice::Apply) {
    close_keep();
    return;
  }
  revert_and_close();
}

void MainWindow::revert_and_close() {
  if (closing_) {
    return;
  }
  if (privileged_.busy()) {
    privileged_.cancel();
    privileged_.wait_until_idle();
  }
  const PrivResult reverted = privileged_.revert();
  if (!reverted.ok) {
    tell(reverted.error.empty() ? "The privileged changes could not be restored." : reverted.error);
    return;
  }
  const bool displays = store_.channel_touched("displays");
  DisplayPage* display = nullptr;
  for (const auto& item : nav_) {
    // A page that was never opened has nothing to put back.
    if (item.page == nullptr) {
      continue;
    }
    if (display == nullptr) {
      display = dynamic_cast<DisplayPage*>(item.page);
    }
    item.page->revert_page();
  }
  const bool uncommitted_display = display != nullptr && display->uncommitted_hardware();
  store_.revert_session();
  if (displays && !uncommitted_display) {
    store_.set_string_untracked("displays", "/Schemes/Apply", "Default");
  }
  if (display != nullptr) {
    const std::string restored = display->restore_session_hardware();
    if (!restored.empty()) {
      tell(restored);
      update_apply();
      return;
    }
  }
  dirty_ids_.clear();
  closing_ = true;
  hide();
}

bool MainWindow::on_delete_event(GdkEventAny*) {
  if (closing_) {
    return false;
  }
  close_revert();
  return true;
}

void MainWindow::rollback_live_changes() {
  if (closing_) {
    return;
  }
  if (privileged_.busy()) {
    privileged_.cancel();
    privileged_.wait_until_idle();
  }
  privileged_.revert();
  const bool displays = store_.channel_touched("displays");
  DisplayPage* display = nullptr;
  for (const auto& item : nav_) {
    // A page that was never opened has nothing to put back.
    if (item.page == nullptr) {
      continue;
    }
    if (display == nullptr) {
      display = dynamic_cast<DisplayPage*>(item.page);
    }
    item.page->revert_page();
  }
  const bool uncommitted_display = display != nullptr && display->uncommitted_hardware();
  store_.revert_session();
  if (displays && !uncommitted_display) {
    store_.set_string_untracked("displays", "/Schemes/Apply", "Default");
  }
  if (display != nullptr) {
    display->restore_session_hardware();
  }
  dirty_ids_.clear();
  closing_ = true;
}

void MainWindow::dump_pages(const std::string& directory) {
  for (std::size_t i = 0; i < nav_.size(); ++i) {
    ensure_page(i);
  }
  dump_dir_ = directory;
  suppress_save_ = true;
  shots_.clear();
  stack_.set_transition_duration(0);
  if (const char* spec = g_getenv("LCOS_SETTINGS_DUMP_SIZE")) {
    int width = 1100;
    int height = 720;
    if (std::sscanf(spec, "%dx%d", &width, &height) == 2 && width > 0 && height > 0) {
      for (int page = 0; page < static_cast<int>(nav_.size()); ++page) {
        Shot shot;
        shot.page = page;
        shot.name = nav_[static_cast<std::size_t>(page)].id + std::string("-") + spec;
        shot.width = width;
        shot.height = height;
        shots_.push_back(shot);
      }
      shot_index_ = 0;
      dump_phase_ = 0;
      resize(width, height);
      dump_timer_.disconnect();
      dump_timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &MainWindow::dump_step), 280);
      return;
    }
  }
  if (g_getenv("LCOS_SETTINGS_DUMP_FAST") != nullptr) {
    const int sizes[][2] = {{1100, 720}, {1000, 550}};
    for (const auto& size : sizes) {
      for (int page = 0; page < static_cast<int>(nav_.size()); ++page) {
        Shot shot;
        shot.page = page;
        shot.frame = 0;
        shot.name = nav_[static_cast<std::size_t>(page)].id + std::string("-") +
                    std::to_string(size[0]) + "x" + std::to_string(size[1]);
        shot.width = size[0];
        shot.height = size[1];
        shots_.push_back(shot);
      }
      Shot keep;
      keep.page = std::max(0, nav_index("display"));
      keep.name = std::string("display-keep-") + std::to_string(size[0]) + "x" +
                  std::to_string(size[1]);
      keep.width = size[0];
      keep.height = size[1];
      keep.keep = true;
      shots_.push_back(keep);
    }
    shot_index_ = 0;
    dump_phase_ = 0;
    resize(1100, 720);
    dump_timer_.disconnect();
    dump_timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &MainWindow::dump_step), 350);
    return;
  }
  for (int page = 0; page < static_cast<int>(nav_.size()); ++page) {
    const int frames = std::max(1, nav_[static_cast<std::size_t>(page)].page->screenshot_count());
    for (int frame = 0; frame < frames; ++frame) {
      Shot shot;
      shot.page = page;
      shot.frame = frame;
      shot.name = nav_[static_cast<std::size_t>(page)].id;
      const std::string suffix = nav_[static_cast<std::size_t>(page)].page->screenshot_suffix(frame);
      if (!suffix.empty()) {
        shot.name += "-" + suffix;
      }
      shot.width = 1100;
      shot.height = 720;
      shots_.push_back(shot);
    }
  }
  const int overview_index = std::max(0, nav_index("overview"));
  const int pin_sizes[][2] = {{900, 600}, {1100, 720}, {1400, 900}};
  for (const auto& size : pin_sizes) {
    Shot pinned;
    pinned.page = overview_index;
    pinned.name = std::string("sidebar-overview-") + std::to_string(size[0]) + "x" +
                  std::to_string(size[1]);
    pinned.width = size[0];
    pinned.height = size[1];
    shots_.push_back(pinned);
  }
  const int overview = overview_index;
  const int display = std::max(0, nav_index("display"));
  const int appearance = std::max(0, nav_index("appearance"));
  const int users = std::max(0, nav_index("users"));
  const int sizes[][2] = {{900, 600}, {1100, 720}, {1400, 900}};
  for (const auto& size : sizes) {
    for (int page : {overview, display, appearance, users}) {
      Shot shot;
      shot.page = page;
      shot.frame = 0;
      shot.name = std::string("redesign-") + nav_[static_cast<std::size_t>(page)].id + "-" +
                  std::to_string(size[0]) + "x" + std::to_string(size[1]);
      shot.width = size[0];
      shot.height = size[1];
      shots_.push_back(shot);
    }
    Shot unsaved;
    unsaved.page = users;
    unsaved.name = std::string("redesign-users-unsaved-") + std::to_string(size[0]) + "x" +
                   std::to_string(size[1]);
    unsaved.width = size[0];
    unsaved.height = size[1];
    unsaved.unsaved = true;
    shots_.push_back(unsaved);
    Shot keep;
    keep.page = display;
    keep.name = std::string("redesign-display-keep-") + std::to_string(size[0]) + "x" +
                std::to_string(size[1]);
    keep.width = size[0];
    keep.height = size[1];
    keep.keep = true;
    shots_.push_back(keep);
  }
  Shot compact;
  compact.page = static_cast<int>(nav_.size()) - 1;
  compact.frame = 1;
  compact.name = "window-short";
  compact.width = 900;
  compact.height = 600;
  shots_.push_back(compact);
  shot_index_ = 0;
  dump_phase_ = 0;
  resize(1100, 720);
  dump_timer_.disconnect();
  dump_timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &MainWindow::dump_step), 400);
}

bool MainWindow::dump_step() {
  if (shot_index_ >= static_cast<int>(shots_.size())) {
    hide();
    return false;
  }
  const Shot& shot = shots_[static_cast<std::size_t>(shot_index_)];
  if (dump_phase_ == 0) {
    if (shot.page >= 0 && shot.page < static_cast<int>(rows_.size()) && rows_[static_cast<std::size_t>(shot.page)]) {
      sidebar_.select_row(*rows_[static_cast<std::size_t>(shot.page)]);
    }
    if (shot.width > 0 && shot.height > 0) {
      resize(shot.width, shot.height);
    } else {
      resize(1100, 720);
    }
    select_nav(shot.page);
    if (shot.width <= 0) {
      resize(1100, 720);
    }
    nav_[static_cast<std::size_t>(shot.page)].page->prepare_screenshot(shot.frame);
    if (shot.unsaved) {
      if (auto* users = dynamic_cast<UsersPage*>(nav_[static_cast<std::size_t>(shot.page)].page)) {
        users->stage_screenshot_edit();
      }
    }
    if (shot.keep) {
      if (auto* display = dynamic_cast<DisplayPage*>(nav_[static_cast<std::size_t>(shot.page)].page)) {
        display->open_keep_preview();
      }
    }
    nav_[static_cast<std::size_t>(shot.page)].page->queue_draw();
    update_apply();
    dump_phase_ = 1;
    return true;
  }
  while (g_main_context_pending(nullptr)) {
    g_main_context_iteration(nullptr, FALSE);
  }
  queue_draw();
  if (auto gdk_window = get_window()) {
    gdk_window->process_updates(true);
  }
  auto window = get_window();
  if (window) {
    const int width = std::max(1, get_allocated_width());
    const int height = std::max(1, get_allocated_height());
    try {
      int origin_x = 0;
      int origin_y = 0;
      window->get_origin(origin_x, origin_y);
      auto root = window->get_display()->get_default_screen()->get_root_window();
      auto pixbuf = Gdk::Pixbuf::create(root, origin_x, origin_y, width, height);
      const std::string path = dump_dir_ + "/" + shot.name + ".png";
      pixbuf->save(path, "png");
      std::cerr << "wrote " << path << "\n";
    } catch (const Glib::Error& error) {
      std::cerr << "screenshot failed: " << error.what() << "\n";
    }
  }
  if (shot.keep) {
    if (auto* display = dynamic_cast<DisplayPage*>(nav_[static_cast<std::size_t>(shot.page)].page)) {
      display->close_keep_preview();
    }
  }
  dump_phase_ = 0;
  ++shot_index_;
  if (shot_index_ >= static_cast<int>(shots_.size())) {
    hide();
    return false;
  }
  return true;
}

}  // namespace lcos
