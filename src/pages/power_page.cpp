// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/power_page.hpp"
#include "i18n.hpp"

#include "logic/power.hpp"
#include "logic/themes.hpp"
#include "logic/ui_copy.hpp"
#include "ui_util.hpp"

#include <gio/gio.h>

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stackswitcher.h>


#include <glib.h>

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace lcos {
namespace {

constexpr const char* kChannel = "xfce4-power-manager";

bool directory_exists(const char* path) {
  return g_file_test(path, G_FILE_TEST_IS_DIR) != 0;
}

bool machine_has_battery() {
  GDir* dir = g_dir_open("/sys/class/power_supply", 0, nullptr);
  if (dir == nullptr) {
    return false;
  }
  bool found = false;
  while (const char* name = g_dir_read_name(dir)) {
    const std::string path =
        std::string("/sys/class/power_supply/") + name + "/type";
    std::ifstream in(path);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (power_supply_type_is_battery(text)) {
      found = true;
      break;
    }
  }
  g_dir_close(dir);
  return found;
}

bool machine_has_lid() { return directory_exists("/proc/acpi/button/lid"); }

struct SleepCaps {
  bool suspend = false;
  bool hibernate = false;
  bool hybrid = false;
  bool known = false;
};

std::string login1_can(const char* method) {
  GError* error = nullptr;
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
  if (bus == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return {};
  }
  GVariant* result = g_dbus_connection_call_sync(
      bus, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
      method, nullptr, G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, &error);
  g_object_unref(bus);
  if (result == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return {};
  }
  const char* answer = nullptr;
  g_variant_get(result, "(&s)", &answer);
  const std::string text = answer != nullptr ? answer : "";
  g_variant_unref(result);
  return text;
}

bool login1_yes(const std::string& answer) { return answer == "yes" || answer == "challenge"; }

// True when elogind (login1) is running now. When it is not, asking it
// would wait for D-Bus activation three times over at startup (TEST-PASS
// M17); the choices then fall back to "unknown".
bool login1_running() {
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
  if (bus == nullptr) {
    return false;
  }
  GVariant* result = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                 "org.freedesktop.DBus", "NameHasOwner",
                                                 g_variant_new("(s)", "org.freedesktop.login1"),
                                                 G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 500, nullptr, nullptr);
  g_object_unref(bus);
  gboolean owned = FALSE;
  if (result != nullptr) {
    g_variant_get(result, "(b)", &owned);
    g_variant_unref(result);
  }
  return owned != FALSE;
}

SleepCaps query_sleep_caps() {
  SleepCaps caps;
  if (!login1_running()) {
    return caps;
  }
  const std::string suspend = login1_can("CanSuspend");
  const std::string hibernate = login1_can("CanHibernate");
  const std::string hybrid = login1_can("CanHybridSleep");
  caps.known = !suspend.empty() || !hibernate.empty() || !hybrid.empty();
  caps.suspend = login1_yes(suspend);
  caps.hibernate = login1_yes(hibernate);
  caps.hybrid = login1_yes(hybrid);
  return caps;
}

void fill_power_choices(Gtk::ComboBoxText& combo, PowerChoiceKind kind, const SleepCaps& caps) {
  combo.remove_all();
  for (const auto& choice :
       power_choices(kind, caps.suspend, caps.hibernate, caps.hybrid, caps.known)) {
    combo.append(choice.id, choice.label);
  }
  if (kind == PowerChoiceKind::Inactivity && combo.get_model()->children().empty()) {
    combo.set_sensitive(false);
    combo.set_tooltip_text(_("Suspend and hibernate are not available on this machine."));
  }
}

void fill_profiles(Gtk::ComboBoxText& combo) {
  combo.append("power-saver", _("Power saver"));
  combo.append("balanced", _("Balanced"));
  combo.append("performance", _("Performance"));
}

// Shows "Never" (or "At once") for 0 and "15 minutes" otherwise, and reads
// either back, so the caption no longer has to explain "0 = never".
void minutes_in_words(Gtk::SpinButton& spin, const char* zero_word) {
  spin.set_numeric(false);
  spin.set_width_chars(10);
  spin.signal_output().connect([&spin, zero_word] {
    spin.set_text(minutes_text(spin.get_value_as_int(), zero_word));
    return true;
  });
  spin.signal_input().connect([&spin, zero_word](double* value) -> int {
    int minutes = 0;
    if (!parse_minutes_text(spin.get_text(), zero_word, &minutes)) {
      return GTK_INPUT_ERROR;
    }
    *value = minutes;
    return TRUE;
  });
}

Gtk::SpinButton* minutes_spin() {
  auto* spin = Gtk::manage(new Gtk::SpinButton());
  spin->set_range(0, 120);
  spin->set_increments(1, 5);
  spin->set_digits(0);
  minutes_in_words(*spin, "Never");
  return spin;
}

void hide_without_show_all(Gtk::Widget& widget) {
  widget.set_no_show_all(true);
  widget.hide();
}

}  // namespace

PowerPage::PowerPage(XfconfStore& store, XrandrBackend& randr) : store_(store) {
  begin_mnemonic_page();
  const SleepCaps caps = query_sleep_caps();
  const bool battery = machine_has_battery();
  const bool lid = machine_has_lid();
  const bool backlight =
      backlight_directory_has_device("/sys/class/backlight") || randr.outputs_have_backlight();
  pack_start(notebook_, Gtk::PACK_EXPAND_WIDGET);

  auto* general = make_vbox(8);
  general->set_border_width(0);
  auto* buttons = make_vbox(8);
  FormGrid button_form(220);
  auto* power = Gtk::manage(new Gtk::ComboBoxText());
  auto* sleep = Gtk::manage(new Gtk::ComboBoxText());
  auto* hibernate = Gtk::manage(new Gtk::ComboBoxText());
  Gtk::ComboBoxText* battery_button = nullptr;
  fill_power_choices(*power, PowerChoiceKind::Button, caps);
  fill_power_choices(*sleep, PowerChoiceKind::Button, caps);
  fill_power_choices(*hibernate, PowerChoiceKind::Button, caps);
  button_form.add(_("Power button"), *power);
  button_form.add(_("Sleep button"), *sleep);
  button_form.add(_("Hibernate button"), *hibernate);
  if (battery) {
    battery_button = Gtk::manage(new Gtk::ComboBoxText());
    fill_power_choices(*battery_button, PowerChoiceKind::Button, caps);
    button_form.add(_("Battery button"), *battery_button);
  }
  buttons->pack_start(button_form.grid(), Gtk::PACK_SHRINK);
  general->pack_start(*make_frame(_("Buttons"), *buttons), Gtk::PACK_SHRINK);
  Gtk::CheckButton* handle_keys = nullptr;
  Gtk::CheckButton* exponential = nullptr;
  Gtk::SpinButton* steps = nullptr;
  if (backlight) {
    auto* bright = make_vbox(8);
    FormGrid bright_keys(220);
    handle_keys = Gtk::manage(new Gtk::CheckButton("Handle display brightness keys"));
    exponential = Gtk::manage(new Gtk::CheckButton("Exponential brightness steps"));
    steps = Gtk::manage(new Gtk::SpinButton());
    steps->set_range(2, 100);
    steps->set_increments(1, 5);
    steps->set_digits(0);
    bright_keys.add_control(*handle_keys);
    bright_keys.add(_("Brightness step count"), *steps);
    bright_keys.add_control(*exponential);
    bright->pack_start(bright_keys.grid(), Gtk::PACK_SHRINK);
    general->pack_start(*make_frame(_("Brightness"), *bright), Gtk::PACK_SHRINK);
  }

  auto* appearance = make_vbox(8);
  FormGrid look_form(220);
  auto* notifications = Gtk::manage(new Gtk::CheckButton("Status notifications"));
  auto* tray = Gtk::manage(new Gtk::CheckButton("System tray icon"));
  look_form.add_control(*notifications);
  look_form.add_control(*tray);
  appearance->pack_start(look_form.grid(), Gtk::PACK_SHRINK);
  general->pack_start(*make_frame(_("Appearance"), *appearance), Gtk::PACK_SHRINK);
  auto* general_note = make_note(
      _("Battery controls stay hidden on a machine with no battery. Existing defaults are left alone until you edit a control."));
  general->pack_start(*general_note, Gtk::PACK_SHRINK);
  notebook_.append_page(*scrolled(*general), "General");

  auto make_supply = [&](bool on_battery) {
    auto* page = make_vbox(8);
    FormGrid form(220);
    auto* inactive = minutes_spin();
    auto* mode = Gtk::manage(new Gtk::ComboBoxText());
    fill_power_choices(*mode, PowerChoiceKind::Inactivity, caps);
    auto* profile = Gtk::manage(new Gtk::ComboBoxText());
    fill_profiles(*profile);
    form.add(_("_When inactive for"), *inactive);
    form.add(_("System sleep mode"), *mode);
    Gtk::ComboBoxText* lid_action = nullptr;
    if (lid) {
      lid_action = Gtk::manage(new Gtk::ComboBoxText());
      fill_power_choices(*lid_action, PowerChoiceKind::Lid, caps);
      form.add(_("When laptop lid is closed"), *lid_action);
    }
    form.add(_("Power profile"), *profile);
    // In a card, like the rest of the page, instead of loose on the tab.
    page->pack_start(*make_frame(_("Sleep and power"), form.grid()), Gtk::PACK_SHRINK);
    const char* inactive_key = on_battery ? "inactivity-on-battery" : "inactivity-on-ac";
    const char* mode_key =
        on_battery ? "inactivity-sleep-mode-on-battery" : "inactivity-sleep-mode-on-ac";
    const char* lid_key = on_battery ? "lid-action-on-battery" : "lid-action-on-ac";
    const char* profile_key = on_battery ? "profile-on-battery" : "profile-on-ac";
    bind_minutes(*inactive, inactive_key, 0);
    bind_uint(*mode, mode_key, 1);
    if (lid_action != nullptr) {
      bind_uint(*lid_action, lid_key, 3);
    }
    bind_string(*profile, profile_key, "balanced");
    if (on_battery) {
      auto* critical = make_vbox(8);
      FormGrid critical_form(220);
      auto* level = Gtk::manage(new Gtk::SpinButton());
      level->set_range(1, 70);
      level->set_increments(1, 5);
      level->set_digits(0);
      auto* action = Gtk::manage(new Gtk::ComboBoxText());
      fill_power_choices(*action, PowerChoiceKind::Button, caps);
      critical_form.add("Critical battery level (%)", *level);
      critical_form.add(_("On critical battery"), *action);
      critical->pack_start(critical_form.grid(), Gtk::PACK_SHRINK);
      page->pack_start(*make_frame(_("Critical power"), *critical), Gtk::PACK_SHRINK);
      bind_minutes(*level, "critical-power-level", 10);
      bind_uint(*action, "critical-power-action", 0);
    }
    return page;
  };

  auto* system = make_vbox(8);
  system->set_border_width(0);
  auto* system_stack = Gtk::manage(new Gtk::Stack());
  auto* system_switcher = Gtk::manage(new Gtk::StackSwitcher());
  system_switcher->set_stack(*system_stack);
  system_switcher->set_halign(Gtk::ALIGN_CENTER);
  system->pack_start(*system_switcher, Gtk::PACK_SHRINK);
  system_stack->add(*make_supply(false), "ac", "On AC");
  auto* battery_system = make_supply(true);
  system_stack->add(*battery_system, "battery", "On battery");
  system_stack->set_visible_child("ac");
  system->pack_start(*system_stack, Gtk::PACK_SHRINK);
  if (!battery) {
    hide_without_show_all(*system_switcher);
    hide_without_show_all(*battery_system);
  }
  // One card for locking: on sleep, and with the screen saver (TEST-PASS
  // M12).
  auto* lock = Gtk::manage(new Gtk::CheckButton("Lock the screen when the computer sleeps"));
  lock->set_tooltip_text(_("The screen is locked when the computer goes to sleep or hibernates."));
  auto* saver_box = make_vbox(8);
  // The two switches sit in the control column, over Start after.
  FormGrid saver_switches;
  saver_switches.add_control(*lock);
  saver_box->pack_start(saver_switches.grid(), Gtk::PACK_SHRINK);
  auto* saver_on = Gtk::manage(new Gtk::CheckButton("Turn the screen saver on"));
  auto* saver_delay = Gtk::manage(new Gtk::SpinButton());
  saver_delay->set_range(1, 240);
  saver_delay->set_increments(1, 5);
  saver_delay->set_digits(0);
  minutes_in_words(*saver_delay, "Never");
  set_accessible_name(*saver_delay, "Start the screen saver after");
  auto* saver_lock = Gtk::manage(new Gtk::CheckButton("Lock the screen with the saver"));
  // On its own at the start of the card, like the Lock checkbox above it.
  saver_switches.add_control(*saver_on);
  // Everything below only matters while the saver is on, so it is hidden,
  // not just greyed out, while the saver is off.
  auto* saver_details = make_vbox(8);
  saver_details->set_name("lcos-saver-details");
  FormGrid details_form(220);
  details_form.add(_("Start after"), *saver_delay);
  details_form.add_control(*saver_lock);
  saver_details->pack_start(details_form.grid(), Gtk::PACK_SHRINK);
  auto* saver_style = Gtk::manage(new Gtk::ComboBoxText());
  saver_style->append(std::to_string(kSaverModeBlank), "Blank screen");
  saver_style->append(std::to_string(kSaverModeRandom), "Random theme");
  saver_style->append(std::to_string(kSaverModeSingle), "One theme");
  auto* saver_theme = Gtk::manage(new Gtk::ComboBoxText());
  const std::vector<SaverTheme> saver_themes = scan_saver_themes(data_roots("applications", false));
  for (const auto& theme : saver_themes) {
    saver_theme->append(theme.id, theme.name);
  }
  auto* saver_cycle = Gtk::manage(new Gtk::SpinButton());
  saver_cycle->set_range(1, 240);
  saver_cycle->set_increments(1, 5);
  saver_cycle->set_digits(0);
  minutes_in_words(*saver_cycle, "Never");
  auto* lock_delay = Gtk::manage(new Gtk::SpinButton());
  lock_delay->set_range(0, 240);
  lock_delay->set_increments(1, 5);
  lock_delay->set_digits(0);
  minutes_in_words(*lock_delay, "At once");
  set_accessible_name(*saver_style, "Screen saver style");
  set_accessible_name(*saver_theme, "Screen saver theme");
  set_accessible_name(*saver_cycle, "Change theme every, minutes");
  set_accessible_name(*lock_delay, "Lock after the saver starts, minutes");
  FormGrid style_form(220);
  style_form.add(_("Style"), *saver_style);
  Gtk::Label* theme_caption = style_form.add(_("Theme"), *saver_theme);
  Gtk::Label* cycle_caption = style_form.add(_("Change theme every"), *saver_cycle);
  Gtk::Label* lock_delay_caption = style_form.add(_("Lock after the saver starts"), *lock_delay);
  saver_details->pack_start(style_form.grid(), Gtk::PACK_SHRINK);
  if (saver_themes.empty()) {
    saver_details->pack_start(
        *make_note(_("No screen saver themes are installed, so the saver blanks the screen.")), Gtk::PACK_SHRINK);
  }
  saver_details->foreach([](Gtk::Widget& child) { child.show_all(); });
  saver_details->set_no_show_all(true);
  for (Gtk::Widget* widget : std::vector<Gtk::Widget*>{theme_caption, saver_theme, cycle_caption, saver_cycle,
                                                        lock_delay_caption, lock_delay}) {
    if (widget != nullptr) {
      widget->set_no_show_all(true);
    }
  }
  saver_box->pack_start(*saver_details, Gtk::PACK_SHRINK);
  system->pack_start(*make_frame(_("Screen saver and lock"), *saver_box), Gtk::PACK_SHRINK);
  constexpr const char* kSaver = "xfce4-screensaver";
  auto sync_saver = [saver_on, saver_style, saver_theme, saver_cycle, saver_lock, lock_delay, saver_details,
                     theme_caption, cycle_caption, lock_delay_caption, have_themes = !saver_themes.empty()] {
    const bool on = saver_on->get_active();
    const int mode = saver_mode_from_stored(std::atoi(saver_style->get_active_id().c_str()));
    saver_details->set_visible(on);
    saver_style->set_sensitive(on);
    const bool theme = on && have_themes && mode == kSaverModeSingle;
    const bool cycle = on && have_themes && mode == kSaverModeRandom;
    const bool delay = on && saver_lock->get_active();
    saver_theme->set_visible(theme);
    theme_caption->set_visible(theme);
    saver_cycle->set_visible(cycle);
    cycle_caption->set_visible(cycle);
    lock_delay->set_visible(delay);
    lock_delay_caption->set_visible(delay);
    saver_theme->set_sensitive(theme);
    saver_cycle->set_sensitive(cycle);
    lock_delay->set_sensitive(delay);
  };
  auto load_saver = [this, saver_on, saver_delay, saver_lock, saver_style, saver_theme, saver_cycle,
                     lock_delay, sync_saver, saver_themes, kSaver] {
    Freeze freeze(freeze_);
    saver_on->set_active(store_.get_bool(kSaver, "/saver/enabled", false));
    const int delay = store_.get_int(kSaver, "/saver/idle-activation/delay", 5);
    saver_delay->set_value(delay < 1 ? 5 : delay);
    saver_lock->set_active(store_.get_bool(kSaver, "/lock/enabled", false));
    const int mode = saver_mode_from_stored(store_.get_int(kSaver, "/saver/mode", kSaverModeBlank));
    saver_style->set_active_id(std::to_string(saver_themes.empty() ? kSaverModeBlank : mode));
    const auto list = store_.get_strings(kSaver, "/saver/themes/list");
    if (!list.empty()) {
      saver_theme->set_active_id(list.front());
    }
    if (saver_theme->get_active_id().empty() && !saver_themes.empty()) {
      saver_theme->set_active(0);
    }
    const int cycle = store_.get_int(kSaver, "/saver/themes/cycle-delay", 10);
    saver_cycle->set_value(cycle < 1 ? 10 : cycle);
    const int lock_after = store_.get_int(kSaver, "/lock/saver-activation/delay", 0);
    lock_delay->set_value(lock_after < 0 ? 0 : lock_after);
    sync_saver();
  };
  load_saver();
  reloaders_.push_back(load_saver);
  saver_on->signal_toggled().connect([this, saver_on, sync_saver, kSaver] {
    sync_saver();
    if (freeze_ > 0) {
      return;
    }
    const bool on = saver_on->get_active();
    store_.set_bool(kSaver, "/saver/enabled", on);
    store_.set_bool(kSaver, "/saver/idle-activation/enabled", on);
  });
  saver_delay->signal_value_changed().connect([this, saver_delay, kSaver] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_int(kSaver, "/saver/idle-activation/delay",
                   std::max(1, saver_delay->get_value_as_int()));
  });
  saver_lock->signal_toggled().connect([this, saver_lock, sync_saver, kSaver] {
    sync_saver();
    if (freeze_ > 0) {
      return;
    }
    const bool on = saver_lock->get_active();
    store_.set_bool(kSaver, "/lock/enabled", on);
    store_.set_bool(kSaver, "/lock/saver-activation/enabled", on);
  });
  auto write_themes = [this, saver_style, saver_theme, saver_themes, kSaver] {
    const int mode = saver_mode_from_stored(std::atoi(saver_style->get_active_id().c_str()));
    const auto current = store_.get_strings(kSaver, "/saver/themes/list");
    const auto list = saver_theme_list_for(mode, saver_theme->get_active_id(), saver_themes, current);
    if (list != current) {
      store_.set_strings(kSaver, "/saver/themes/list", list);
    }
  };
  saver_style->signal_changed().connect([this, saver_style, sync_saver, write_themes, kSaver] {
    sync_saver();
    if (freeze_ > 0 || saver_style->get_active_id().empty()) {
      return;
    }
    store_.set_int(kSaver, "/saver/mode",
                   saver_mode_from_stored(std::atoi(saver_style->get_active_id().c_str())));
    write_themes();
  });
  saver_theme->signal_changed().connect([this, write_themes] {
    if (freeze_ > 0) {
      return;
    }
    write_themes();
  });
  saver_cycle->signal_value_changed().connect([this, saver_cycle, kSaver] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_int(kSaver, "/saver/themes/cycle-delay", std::max(1, saver_cycle->get_value_as_int()));
  });
  lock_delay->signal_value_changed().connect([this, lock_delay, kSaver] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_int(kSaver, "/lock/saver-activation/delay", std::max(0, lock_delay->get_value_as_int()));
  });
  FormGrid logind;
  auto* handle_power = Gtk::manage(new Gtk::CheckButton("Let the system handle the _power key", true));
  auto* handle_suspend = Gtk::manage(new Gtk::CheckButton("Let the system handle the _sleep key", true));
  auto* handle_hibernate =
      Gtk::manage(new Gtk::CheckButton("Let the system handle the _hibernate key", true));
  auto* handle_lid = Gtk::manage(new Gtk::CheckButton("Let the system handle closing the _lid", true));
  logind.add_control(*handle_power);
  logind.add_control(*handle_suspend);
  logind.add_control(*handle_hibernate);
  logind.add_control(*handle_lid);
  // A note like the other cards' notes, not body text.
  logind.add_control(*make_note(
      "Leave these off so the settings on this page decide what the keys and the lid do. Turn one on only if "
      "the login system (elogind) should handle it instead."));
  system->pack_start(*make_frame(_("Power keys and lid"), logind.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*scrolled(*system), "System");

  auto make_display = [&](bool on_battery, Gtk::SpinButton*& blank_out, Gtk::SpinButton*& off_out) {
    auto* page = make_vbox(8);
    auto* dpms = make_vbox(8);
    FormGrid form(220);
    auto* blank = minutes_spin();
    auto* off = minutes_spin();
    form.add(_("_Put the display to sleep after\n(minutes, 0 = never)"), *blank);
    form.add(_("_Switch off after\n(minutes, 0 = never)"), *off);
    dpms->pack_start(form.grid(), Gtk::PACK_SHRINK);
    page->pack_start(*make_frame(_("Display power management"), *dpms), Gtk::PACK_SHRINK);
    if (backlight) {
      auto* bright = make_vbox(8);
      FormGrid bright_form(220);
      auto* level = Gtk::manage(new Gtk::SpinButton());
      level->set_range(1, 100);
      level->set_increments(1, 10);
      level->set_digits(0);
      auto* delay = Gtk::manage(new Gtk::SpinButton());
      delay->set_range(0, 60);
      delay->set_increments(1, 6);
      delay->set_digits(0);
      bright_form.add("On _inactivity reduce to (%)", *level);
      bright_form.add(_("_Reduce after\n(0 = never, steps of 10 seconds)"), *delay);
      bright->pack_start(bright_form.grid(), Gtk::PACK_SHRINK);
      page->pack_start(*make_frame(_("Brightness reduction"), *bright), Gtk::PACK_SHRINK);
      const char* level_key = on_battery ? "brightness-level-on-battery" : "brightness-level-on-ac";
      const char* delay_key = on_battery ? "brightness-on-battery" : "brightness-on-ac";
      bind_minutes(*level, level_key, on_battery ? 20 : 80);
      bind_brightness_delay(*delay, delay_key, on_battery ? 300 : 9);
    }
    const char* blank_key = on_battery ? "dpms-on-battery-sleep" : "dpms-on-ac-sleep";
    const char* off_key = on_battery ? "dpms-on-battery-off" : "dpms-on-ac-off";
    bind_minutes(*blank, blank_key, on_battery ? 5 : 10);
    bind_minutes(*off, off_key, on_battery ? 10 : 15);
    blank_out = blank;
    off_out = off;
    return page;
  };

  auto* display = make_vbox(8);
  display->set_border_width(0);
  auto* presentation = Gtk::manage(new Gtk::CheckButton("_Presentation mode", true));
  presentation->set_tooltip_text(_("Keeps the display awake and stops inactivity actions while you present."));
  auto* dpms_enabled = Gtk::manage(new Gtk::CheckButton("Enable display _power management", true));
  // The switches and the blanking mode share one card and the shared
  // caption and control columns.
  FormGrid mode_form(220);
  mode_form.add_control(*presentation);
  mode_form.add_control(*dpms_enabled);
  auto* sleep_mode = Gtk::manage(new Gtk::ComboBoxText());
  fill_power_choices(*sleep_mode, PowerChoiceKind::Dpms, caps);
  mode_form.add(_("_Blanking mode"), *sleep_mode);
  display->pack_start(*make_frame(_("Display"), mode_form.grid()), Gtk::PACK_SHRINK);
  auto* display_stack = Gtk::manage(new Gtk::Stack());
  auto* display_switcher = Gtk::manage(new Gtk::StackSwitcher());
  display_switcher->set_stack(*display_stack);
  display_switcher->set_halign(Gtk::ALIGN_CENTER);
  display->pack_start(*display_switcher, Gtk::PACK_SHRINK);
  Gtk::SpinButton *ac_blank = nullptr, *ac_off = nullptr;
  Gtk::SpinButton *bat_blank = nullptr, *bat_off = nullptr;
  display_stack->add(*make_display(false, ac_blank, ac_off), "ac", "On AC");
  auto* battery_display = make_display(true, bat_blank, bat_off);
  display_stack->add(*battery_display, "battery", "On battery");
  display_stack->set_visible_child("ac");
  display->pack_start(*display_stack, Gtk::PACK_SHRINK);
  if (!battery) {
    hide_without_show_all(*display_switcher);
    hide_without_show_all(*battery_display);
  }
  notebook_.append_page(*scrolled(*display), "Display");

  auto* devices = make_vbox(8);
  devices->set_border_width(0);
  device_empty_.set_line_wrap(true);
  device_empty_.set_justify(Gtk::JUSTIFY_CENTER);
  device_empty_.set_halign(Gtk::ALIGN_CENTER);
  device_empty_.set_valign(Gtk::ALIGN_CENTER);
  device_empty_.set_margin_top(28);
  device_empty_.set_margin_bottom(28);
  device_empty_.set_margin_start(16);
  device_empty_.set_margin_end(16);
  device_empty_.set_max_width_chars(48);
  auto* empty_wrap = make_vbox(8);
  empty_wrap->set_valign(Gtk::ALIGN_CENTER);
  empty_wrap->pack_start(device_empty_, Gtk::PACK_SHRINK);
  device_face_.add(*empty_wrap, "empty");
  auto* device_body = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  device_list_.set_selection_mode(Gtk::SELECTION_BROWSE);
  set_accessible_name(device_list_, "Power devices");
  device_list_.set_size_request(220, -1);
  auto* list_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*list_scroll);
  list_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  list_scroll->add(device_list_);
  device_body->pack_start(*list_scroll, Gtk::PACK_SHRINK);
  detail_grid_.set_row_spacing(6);
  detail_grid_.set_column_spacing(12);
  detail_grid_.set_margin_top(4);
  auto* detail_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*detail_scroll);
  detail_scroll->add(detail_grid_);
  device_body->pack_start(*detail_scroll, Gtk::PACK_EXPAND_WIDGET);
  device_face_.add(*device_body, "list");
  devices->pack_start(device_face_, Gtk::PACK_EXPAND_WIDGET);
  device_list_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (row == nullptr) {
      return;
    }
    show_device(row->get_name());
  });
  upower_changed_ = upower_.changed.connect(sigc::mem_fun(*this, &PowerPage::refresh_devices));
  upower_.start();
  refresh_devices();
  notebook_.append_page(*scrolled(*devices), "Devices");

  bind_uint(*power, "power-button-action", 0);
  bind_uint(*sleep, "sleep-button-action", 0);
  bind_uint(*hibernate, "hibernate-button-action", 0);
  if (battery_button != nullptr) {
    bind_uint(*battery_button, "battery-button-action", 0);
  }
  if (handle_keys != nullptr && steps != nullptr && exponential != nullptr) {
    bind_bool(*handle_keys, "handle-brightness-keys", true);
    bind_minutes(*steps, "brightness-step-count", 10);
    bind_bool(*exponential, "brightness-exponential", false);
  }
  bind_bool(*notifications, "general-notification", true);
  bind_bool(*tray, "show-tray-icon", false);
  bind_bool(*presentation, "presentation-mode", false);
  bind_bool(*dpms_enabled, "dpms-enabled", true);
  {
    Freeze freeze(freeze_);
    std::string value = store_.get_string(kChannel, prop("dpms-sleep-mode"), "Standby");
    // xfpm treats "Off" as Suspend. Do not offer it.
    if (value == "Off") {
      value = "Suspend";
    }
    sleep_mode->set_active_id(value);
    if (sleep_mode->get_active_row_number() < 0) {
      sleep_mode->set_active_id("Standby");
    }
  }
  sleep_mode->signal_changed().connect([this, sleep_mode] {
    if (freeze_ > 0 || sleep_mode->get_active_id().empty()) {
      return;
    }
    const std::string mode = sleep_mode->get_active_id();
    if (mode == "Standby" || mode == "Suspend") {
      store_.set_string(kChannel, prop("dpms-sleep-mode"), mode);
    }
  });
  bind_bool(*lock, "lock-screen-suspend-hibernate", true);
  bind_bool(*handle_power, "logind-handle-power-key", false);
  bind_bool(*handle_suspend, "logind-handle-suspend-key", false);
  bind_bool(*handle_hibernate, "logind-handle-hibernate-key", false);
  bind_bool(*handle_lid, "logind-handle-lid-switch", false);

  const bool dpms_on = dpms_enabled->get_active();
  ac_blank->set_sensitive(dpms_on);
  ac_off->set_sensitive(dpms_on);
  if (battery && bat_blank != nullptr && bat_off != nullptr) {
    bat_blank->set_sensitive(dpms_on);
    bat_off->set_sensitive(dpms_on);
  }
  dpms_enabled->signal_toggled().connect(
      [dpms_enabled, ac_blank, ac_off, bat_blank, bat_off, battery] {
        const bool on = dpms_enabled->get_active();
        ac_blank->set_sensitive(on);
        ac_off->set_sensitive(on);
        if (battery && bat_blank != nullptr && bat_off != nullptr) {
          bat_blank->set_sensitive(on);
          bat_off->set_sensitive(on);
        }
      });
}

PowerPage::~PowerPage() { upower_changed_.disconnect(); }

Gtk::Widget* PowerPage::scrolled(Gtk::Widget& child) { return make_page_scroll(child); }

void PowerPage::reload_from_store() {
  for (const auto& load : reloaders_) {
    load();
  }
}

std::string PowerPage::prop(const char* leaf) const {
  return std::string("/xfce4-power-manager/") + leaf;
}

void PowerPage::bind_uint(Gtk::ComboBoxText& combo, const char* leaf, unsigned fallback) {
  auto load = [this, &combo, leaf, fallback] {
    Freeze freeze(freeze_);
    const unsigned value = store_.get_uint(kChannel, prop(leaf), fallback);
    combo.set_active_id(std::to_string(value));
    if (combo.get_active_id().empty()) {
      combo.set_active(0);
    }
  };
  load();
  reloaders_.push_back(load);
  combo.signal_changed().connect([this, &combo, leaf] {
    if (freeze_ > 0 || combo.get_active_id().empty()) {
      return;
    }
    try {
      store_.set_uint(kChannel, prop(leaf),
                      static_cast<unsigned>(std::stoul(std::string(combo.get_active_id()))));
    } catch (...) {
    }
  });
}

void PowerPage::bind_minutes(Gtk::SpinButton& spin, const char* leaf, unsigned fallback) {
  auto load = [this, &spin, leaf, fallback] {
    Freeze freeze(freeze_);
    spin.set_value(store_.get_uint(kChannel, prop(leaf), fallback));
  };
  load();
  reloaders_.push_back(load);
  spin.signal_value_changed().connect([this, &spin, leaf] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_uint(kChannel, prop(leaf), static_cast<unsigned>(std::max(0, spin.get_value_as_int())));
  });
}

void PowerPage::bind_bool(Gtk::CheckButton& check, const char* leaf, bool fallback) {
  auto load = [this, &check, leaf, fallback] {
    Freeze freeze(freeze_);
    check.set_active(store_.get_bool(kChannel, prop(leaf), fallback));
  };
  load();
  reloaders_.push_back(load);
  check.signal_toggled().connect([this, &check, leaf] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, prop(leaf), check.get_active());
  });
}

void PowerPage::bind_string(Gtk::ComboBoxText& combo, const char* leaf,
                            const std::string& fallback) {
  auto load = [this, &combo, leaf, fallback] {
    Freeze freeze(freeze_);
    std::string value = store_.get_string(kChannel, prop(leaf), fallback);
    if (value.empty()) {
      value = fallback;
    }
    combo.set_active_id(value);
    if (combo.get_active_row_number() < 0) {
      combo.append(value, value);
      combo.set_active_id(value);
    }
  };
  load();
  reloaders_.push_back(load);
  combo.signal_changed().connect([this, &combo, leaf] {
    if (freeze_ > 0 || combo.get_active_id().empty()) {
      return;
    }
    store_.set_string(kChannel, prop(leaf), combo.get_active_id());
  });
}

void PowerPage::bind_brightness_delay(Gtk::SpinButton& spin, const char* leaf,
                                      unsigned fallback) {
  auto load = [this, &spin, leaf, fallback] {
    Freeze freeze(freeze_);
    const unsigned stored = store_.get_uint(kChannel, prop(leaf), fallback);
    spin.set_value(brightness_slider_from_delay(stored));
  };
  load();
  reloaders_.push_back(load);
  spin.signal_value_changed().connect([this, &spin, leaf] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_uint(kChannel, prop(leaf), brightness_delay_from_slider(spin.get_value_as_int()));
  });
}

void PowerPage::prepare_screenshot(int index) {
  if (index >= 0 && index < notebook_.get_n_pages()) {
    notebook_.set_current_page(index);
  }
}

std::string PowerPage::screenshot_suffix(int index) const {
  switch (index) {
    case 0:
      return "general";
    case 1:
      return "system";
    case 2:
      return "display";
    case 3:
      return "devices";
    default:
      return {};
  }
}

void PowerPage::refresh_devices() {
  const auto rows = device_list_.get_children();
  for (auto* child : rows) {
    device_list_.remove(*child);
  }
  if (!upower_.available()) {
    const std::string detail = upower_.message().empty()
                                   ? "UPower is not available."
                                   : upower_.message();
    device_empty_.set_text("No power devices to show.\n\n" + detail +
                           "\n\nBatteries and power supplies appear here, with their charge and capacity, while UPower is running.");
    device_face_.set_visible_child("empty");
    return;
  }
  if (upower_.devices().empty()) {
    device_empty_.set_text(
        _("No power devices are connected.\n\nWhen UPower reports a battery or a power supply, it is listed here with its charge, state, and capacity."));
    device_face_.set_visible_child("empty");
    return;
  }
  device_face_.set_visible_child("list");
  bool kept = false;
  for (const auto& device : upower_.devices()) {
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    row->set_name(device.path);
    auto* line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
    line->set_margin_top(6);
    line->set_margin_bottom(6);
    line->set_margin_start(6);
    line->set_margin_end(6);
    auto* icon = Gtk::manage(new Gtk::Image());
    const std::string icon_name = device.icon.empty() ? "battery-missing-symbolic" : device.icon;
    icon->set_from_icon_name(icon_name, Gtk::ICON_SIZE_DND);
    icon->set_pixel_size(36);
    auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    const std::string title = !device.model.empty() ? device.model : upower_kind_name(device.kind);
    auto* name = make_label(title);
    name->set_ellipsize(Pango::ELLIPSIZE_END);
    std::string subtitle = upower_state_name(device.state);
    if (device.kind == 1 && device.online) {
      subtitle = "Plugged in";
    }
    if (device.percentage >= 0 && device.kind != 1) {
      subtitle = std::to_string(static_cast<int>(device.percentage + 0.5)) + "% · " + subtitle;
    }
    auto* sub = make_label(subtitle);
    sub->get_style_context()->add_class("lcos-subtitle");
    sub->set_ellipsize(Pango::ELLIPSIZE_END);
    text->pack_start(*name, Gtk::PACK_SHRINK);
    text->pack_start(*sub, Gtk::PACK_SHRINK);
    line->pack_start(*icon, Gtk::PACK_SHRINK);
    line->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
    row->add(*line);
    device_list_.append(*row);
    if (device.path == selected_device_) {
      device_list_.select_row(*row);
      kept = true;
    }
  }
  device_list_.show_all();
  if (!kept) {
    if (auto* first = device_list_.get_row_at_index(0)) {
      device_list_.select_row(*first);
    }
  }
}

void PowerPage::show_device(const std::string& path) {
  selected_device_ = path;
  const UpDeviceInfo* device = nullptr;
  for (const auto& item : upower_.devices()) {
    if (item.path == path) {
      device = &item;
      break;
    }
  }
  const auto children = detail_grid_.get_children();
  for (auto* child : children) {
    detail_grid_.remove(*child);
  }
  if (device == nullptr) {
    return;
  }
  int row = 0;
  auto add = [&](const Glib::ustring& caption, const std::string& value) {
    if (value.empty()) {
      return;
    }
    auto* label = make_label(caption);
    label->set_size_request(168, -1);
    auto* text = make_label(value);
    text->set_line_wrap(true);
    text->set_hexpand(true);
    detail_grid_.attach(*label, 0, row, 1, 1);
    detail_grid_.attach(*text, 1, row, 1, 1);
    ++row;
  };
  const std::string short_path =
      path.rfind("/org/freedesktop/UPower/devices/", 0) == 0
          ? path.substr(std::strlen("/org/freedesktop/UPower/devices/"))
          : path;
  add(_("Device"), short_path);
  add(_("Type"), upower_kind_name(device->kind));
  add(_("Model"), device->model);
  add(_("Vendor"), device->vendor);
  add(_("Serial"), device->serial);
  add(_("Technology"), device->kind == 1 ? std::string() : upower_technology_name(device->technology));
  if (device->kind == 1) {
    add(_("State"), device->online ? "Plugged in" : "Unplugged");
  } else {
    add(_("State"), upower_state_name(device->state));
    if (device->percentage >= 0) {
      add(_("Current charge"), std::to_string(static_cast<int>(device->percentage + 0.5)) + "%");
    }
  }
  add(_("Energy"), format_upower_measure(device->energy, "Wh"));
  if (device->energy_full > 0 && device->energy_full_design > 0) {
    const int ratio =
        static_cast<int>(device->energy_full / device->energy_full_design * 100.0 + 0.5);
    add(_("Fully charged"), format_upower_measure(device->energy_full, "Wh") + " (" +
                             std::to_string(ratio) + "%)");
  } else {
    add(_("Fully charged"), format_upower_measure(device->energy_full, "Wh"));
  }
  add(_("Fully charged (design)"), format_upower_measure(device->energy_full_design, "Wh"));
  add(_("Energy empty"), format_upower_measure(device->energy_empty, "Wh"));
  add(_("Energy rate"), format_upower_measure(device->energy_rate, "W"));
  add(_("Voltage"), format_upower_measure(device->voltage, "V"));
  if (device->capacity > 0) {
    add(_("Capacity"), std::to_string(static_cast<int>(device->capacity + 0.5)) + "%");
  }
  add(_("Time to empty"), format_upower_duration(device->time_to_empty));
  add(_("Time to full"), format_upower_duration(device->time_to_full));
  detail_grid_.show_all();
}

}  // namespace lcos
