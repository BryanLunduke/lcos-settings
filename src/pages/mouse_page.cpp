// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/mouse_page.hpp"
#include "i18n.hpp"

#include "logic/names.hpp"
#include "logic/themes.hpp"
#include "ui_util.hpp"

#include <gtkmm/button.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>

namespace lcos {
namespace {
// The first Cursor theme entry: leave the theme to the system.
constexpr const char* kSystemCursor = "\x01system";

// Other pointer devices that stay on when `except` is turned off.
int pointer_devices_left(const std::vector<PointerDevice>& devices, const PointerDevice* except) {
  int left = 0;
  for (const auto& device : devices) {
    if (except == nullptr || device.id != except->id) {
      ++left;
    }
  }
  return left;
}
}  // namespace

namespace {

constexpr const char* kDeviceEnabled = "Device Enabled";
constexpr const char* kTap = "libinput Tapping Enabled";
constexpr const char* kNatural = "libinput Natural Scrolling Enabled";
constexpr const char* kDisableTyping = "libinput Disable While Typing Enabled";
constexpr const char* kScrollMethod = "libinput Scroll Method Enabled";
constexpr const char* kClickMethod = "libinput Click Method Enabled";
constexpr const char* kMiddle = "libinput Middle Emulation Enabled";

}  // namespace

MousePage::MousePage(XfconfStore& store, PointerBackend& pointers)
    : store_(store),
      pointers_(pointers),
      right_handed_(_("Right-handed")),
      left_handed_(_("Left-handed")),
      acceleration_(Gtk::ORIENTATION_HORIZONTAL),
      threshold_(Gtk::ORIENTATION_HORIZONTAL) {
  begin_mnemonic_page();
  left_handed_.join_group(right_handed_);
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  auto* page = make_vbox(4);
  page->set_border_width(0);
  scroll->add(*page);
  pack_start(*scroll, Gtk::PACK_EXPAND_WIDGET);

  auto* device_box = make_vbox(8);
  FormGrid device_form;
  device_form.add(_("Device"), device_);
  enabled_.set_label(_("Device enabled"));
  device_form.add_control(enabled_);
  auto* hands = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  hands->pack_start(right_handed_, Gtk::PACK_SHRINK);
  hands->pack_start(left_handed_, Gtk::PACK_SHRINK);
  device_form.add(_("Buttons"), *hands);
  acceleration_.set_range(0, 10);
  acceleration_.set_increments(0.1, 1);
  acceleration_.set_digits(1);
  acceleration_.set_value(5);
  // TEST-PASS L40: words at the ends instead of a bare "5.0".
  acceleration_.set_draw_value(false);
  acceleration_.add_mark(0, Gtk::POS_BOTTOM, "Slow");
  acceleration_.add_mark(5, Gtk::POS_BOTTOM, "Default");
  acceleration_.add_mark(10, Gtk::POS_BOTTOM, "Fast");
  threshold_.set_range(1, 30);
  threshold_.set_increments(1, 5);
  threshold_.set_digits(0);
  threshold_.set_value(4);
  threshold_.signal_format_value().connect([](double value) -> Glib::ustring {
    return std::to_string(static_cast<int>(value + 0.5)) + " px";
  });
  threshold_.set_tooltip_text(_("How far the pointer moves before it speeds up"));
  reverse_.set_label(_("Reverse scrolling"));
  device_form.add(_("Speed"), acceleration_);
  device_form.add(_("Speed up after"), threshold_);
  device_form.add_control(reverse_);
  device_note_ = make_label("");
  device_note_->set_line_wrap(true);
  device_form.add_full(*device_note_);
  auto* reset = Gtk::manage(new Gtk::Button("Reset to defaults"));
  reset->set_halign(Gtk::ALIGN_START);
  reset->set_tooltip_text(_("Put this device's pointer settings back to the defaults"));
  // In the control column, like the buttons inside other forms.
  device_form.add_control(*reset);
  reset->signal_clicked().connect([this] {
    const PointerDevice* device = current();
    if (device == nullptr || device->xfconf_name.empty()) {
      return;
    }
    store_.reset("pointers", "/" + device->xfconf_name, true);
    show_device();
  });
  device_box->pack_start(device_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Device"), *device_box), Gtk::PACK_SHRINK);

  auto* touch = make_vbox(8);
  tap_.set_label(_("Tap to click"));
  natural_.set_label(_("Natural scrolling"));
  disable_typing_.set_label(_("Disable this touchpad while typing"));
  disable_typing_global_.set_label(_("Disable touchpads while typing (all devices)"));
  typing_duration_.set_range(0.1, 5.0);
  typing_duration_.set_increments(0.1, 0.5);
  typing_duration_.set_digits(1);
  scroll_method_.append("two-finger", _("Two-finger scrolling"));
  scroll_method_.append("edge", _("Edge scrolling"));
  scroll_method_.append("button", _("Button scrolling"));
  scroll_method_.append("none", _("No scrolling"));
  click_method_.append("button-areas", _("Bottom button areas"));
  click_method_.append("clickfinger", _("Click with two or three fingers"));
  click_method_.append("none", _("Off"));
  middle_.set_label(_("Middle click emulation"));
  FormGrid touch_form;
  touch_form.add_control(tap_);
  touch_form.add_control(natural_);
  touch_form.add_control(disable_typing_);
  touch_form.add(_("Scrolling"), scroll_method_);
  touch_form.add(_("Click method"), click_method_);
  touch_form.add_control(middle_);
  touch->pack_start(touch_form.grid(), Gtk::PACK_SHRINK);
  touch_group_ = make_frame(_("Touchpad"), *touch);
  page->pack_start(*touch_group_, Gtk::PACK_SHRINK);
  auto* typing = make_vbox(8);
  FormGrid typing_form;
  typing_form.add_control(disable_typing_global_);
  typing_form.add(_("Typing pause (seconds)"), typing_duration_);
  typing->pack_start(typing_form.grid(), Gtk::PACK_SHRINK);
  typing_group_ = make_frame(_("While typing"), *typing);
  page->pack_start(*typing_group_, Gtk::PACK_SHRINK);

  auto* behavior = make_vbox(8);
  double_time_.set_range(100, 2000);
  double_time_.set_increments(10, 50);
  double_time_.set_digits(0);
  double_distance_.set_range(1, 20);
  double_distance_.set_increments(1, 2);
  double_distance_.set_digits(0);
  drag_.set_range(1, 32);
  drag_.set_increments(1, 4);
  drag_.set_digits(0);
  FormGrid behavior_form;
  behavior_form.add(_("Double-click time (ms)"), double_time_);
  behavior_form.add(_("Double-click distance"), double_distance_);
  behavior_form.add(_("Drag threshold"), drag_);
  behavior->pack_start(behavior_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Behavior"), *behavior), Gtk::PACK_SHRINK);

  auto* theme = make_vbox(8);
  cursor_size_.set_range(0, 128);
  cursor_size_.set_increments(1, 8);
  cursor_size_.set_digits(0);
  FormGrid theme_form;
  cursor_theme_.set_size_request(220, -1);
  theme_form.add(_("Cursor theme"), cursor_theme_);
  theme_form.add(_("Cursor size (0 = default)"), cursor_size_);
  theme->pack_start(theme_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Cursor"), *theme), Gtk::PACK_SHRINK);

  device_.signal_changed().connect([this] {
    if (freeze_ == 0) {
      show_device();
    }
  });
  enabled_.signal_toggled().connect([this] {
    if (freeze_ != 0) {
      return;
    }
    // TEST-PASS L40: turning off the only pointer leaves no way to click
    // anything, so ask first.
    if (!enabled_.get_active() && pointer_devices_left(devices_, current()) == 0 &&
        !confirm_action(*this, "Turn off the only pointer?",
                        "This is the only mouse or touchpad. With it off you will need the keyboard "
                        "to turn it back on.",
                        "_Turn Off")) {
      Freeze freeze(freeze_);
      enabled_.set_active(true);
      return;
    }
    write_bool_atom(kDeviceEnabled, enabled_.get_active());
  });
  right_handed_.signal_toggled().connect([this] {
    if (freeze_ > 0 || current() == nullptr) {
      return;
    }
    store_.set_bool("pointers", pointer_prop(current()->xfconf_name, "RightHanded"),
                    right_handed_.get_active());
  });
  reverse_.signal_toggled().connect([this] {
    if (freeze_ > 0 || current() == nullptr) {
      return;
    }
    store_.set_bool("pointers", pointer_prop(current()->xfconf_name, "ReverseScrolling"),
                    reverse_.get_active());
  });
  acceleration_.signal_value_changed().connect([this] {
    if (freeze_ > 0 || current() == nullptr) {
      return;
    }
    store_.set_double("pointers", pointer_prop(current()->xfconf_name, "Acceleration"),
                      acceleration_.get_value());
  });
  threshold_.signal_value_changed().connect([this] {
    if (freeze_ > 0 || current() == nullptr) {
      return;
    }
    store_.set_int("pointers", pointer_prop(current()->xfconf_name, "Threshold"),
                   static_cast<int>(threshold_.get_value()));
  });
  tap_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      write_bool_atom(kTap, tap_.get_active());
    }
  });
  natural_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      write_bool_atom(kNatural, natural_.get_active());
    }
  });
  disable_typing_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      write_bool_atom(kDisableTyping, disable_typing_.get_active());
    }
  });
  middle_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      write_bool_atom(kMiddle, middle_.get_active());
    }
  });
  scroll_method_.signal_changed().connect([this] {
    if (freeze_ == 0) {
      write_scroll_method();
    }
  });
  click_method_.signal_changed().connect([this] {
    if (freeze_ > 0 || current() == nullptr) {
      return;
    }
    int areas = 0;
    int fingers = 0;
    const std::string id = click_method_.get_active_id();
    if (id == "button-areas") {
      areas = 1;
    } else if (id == "clickfinger") {
      fingers = 1;
    }
    store_.set_ints("pointers", pointer_xinput_prop(current()->xfconf_name, kClickMethod),
                    {areas, fingers});
  });
  disable_typing_global_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("pointers", "/DisableTouchpadWhileTyping",
                      disable_typing_global_.get_active());
    }
    typing_duration_.set_sensitive(disable_typing_global_.get_active());
  });
  typing_duration_.signal_value_changed().connect([this] {
    if (freeze_ == 0) {
      store_.set_double("pointers", "/DisableTouchpadDuration", typing_duration_.get_value());
    }
  });
  double_time_.signal_value_changed().connect([this] {
    if (freeze_ == 0) {
      store_.set_int("xsettings", "/Net/DoubleClickTime", double_time_.get_value_as_int());
    }
  });
  double_distance_.signal_value_changed().connect([this] {
    if (freeze_ == 0) {
      store_.set_int("xsettings", "/Net/DoubleClickDistance", double_distance_.get_value_as_int());
    }
  });
  drag_.signal_value_changed().connect([this] {
    if (freeze_ == 0) {
      store_.set_int("xsettings", "/Net/DndDragThreshold", drag_.get_value_as_int());
    }
  });
  cursor_theme_.signal_changed().connect([this] {
    if (freeze_ == 0 && cursor_theme_.get_active_row_number() == 0 &&
        cursor_theme_.get_active_id() == kSystemCursor) {
      store_.reset("xsettings", "/Gtk/CursorThemeName", false);
    } else if (freeze_ == 0 && !cursor_theme_.get_active_id().empty()) {
      store_.set_string("xsettings", "/Gtk/CursorThemeName", cursor_theme_.get_active_id());
    }
  });
  cursor_size_.signal_value_changed().connect([this] {
    if (freeze_ == 0) {
      store_.set_int("xsettings", "/Gtk/CursorThemeSize", cursor_size_.get_value_as_int());
    }
  });

  reload_devices();
  {
    Freeze freeze(freeze_);
    double_time_.set_value(store_.get_int("xsettings", "/Net/DoubleClickTime", 400));
    double_distance_.set_value(store_.get_int("xsettings", "/Net/DoubleClickDistance", 5));
    drag_.set_value(store_.get_int("xsettings", "/Net/DndDragThreshold", 8));
    disable_typing_global_.set_active(
        store_.get_bool("pointers", "/DisableTouchpadWhileTyping", false));
    typing_duration_.set_value(store_.get_double("pointers", "/DisableTouchpadDuration", 2.0));
    typing_duration_.set_sensitive(disable_typing_global_.get_active());
    const auto themes = scan_cursor_themes(data_roots("icons", true));
    const std::string current = store_.get_string("xsettings", "/Gtk/CursorThemeName", "");
    bool saw = current.empty();
    // TEST-PASS L40: never an empty menu; "System default" is the unset value.
    cursor_theme_.append(kSystemCursor, "System default");
    for (const auto& theme : themes) {
      cursor_theme_.append(theme.id, theme.name);
      if (theme.id == current) {
        saw = true;
      }
    }
    if (!current.empty() && !saw) {
      cursor_theme_.append(current, current);
    }
    if (!current.empty()) {
      cursor_theme_.set_active_id(current);
    } else {
      cursor_theme_.set_active(0);
    }
    cursor_size_.set_value(store_.get_int("xsettings", "/Gtk/CursorThemeSize", 0));
  }
  show_all();
  // show_all() reveals widgets hidden before it. Hide the touchpad cards
  // again, and keep show_all from bringing them back.
  if (touch_group_ != nullptr) {
    touch_group_->set_no_show_all(true);
  }
  if (typing_group_ != nullptr) {
    typing_group_->set_no_show_all(true);
  }
  show_device();
}

void MousePage::reload_devices() {
  devices_ = pointers_.list();
  Freeze freeze(freeze_);
  device_.remove_all();
  for (const auto& item : devices_) {
    device_.append(item.xfconf_name, item.name);
  }
  if (!devices_.empty()) {
    device_.set_active(0);
  }
  show_device();
}

const PointerDevice* MousePage::current() const {
  const int index = device_.get_active_row_number();
  if (index < 0 || index >= static_cast<int>(devices_.size())) {
    return nullptr;
  }
  return &devices_[static_cast<std::size_t>(index)];
}

void MousePage::show_device() {
  Freeze freeze(freeze_);
  const PointerDevice* device = current();
  const bool have = device != nullptr;
  enabled_.set_sensitive(have && device->has_atom(kDeviceEnabled));
  right_handed_.set_sensitive(have);
  left_handed_.set_sensitive(have);
  acceleration_.set_sensitive(have);
  threshold_.set_sensitive(have);
  reverse_.set_sensitive(have);
  bool any_touchpad = false;
  for (const auto& item : devices_) {
    if (item.touchpad) {
      any_touchpad = true;
      break;
    }
  }
  if (touch_group_ != nullptr) {
    touch_group_->set_visible(any_touchpad);
  }
  if (typing_group_ != nullptr) {
    typing_group_->set_visible(any_touchpad);
  }
  const bool touch = have && device->touchpad;
  tap_.set_sensitive(touch);
  natural_.set_sensitive(touch);
  disable_typing_.set_sensitive(touch);
  scroll_method_.set_sensitive(touch);
  click_method_.set_sensitive(touch);
  middle_.set_sensitive(touch);
  if (!have) {
    device_note_->set_text(_("No pointer devices were found."));
    return;
  }
  if (!any_touchpad) {
    device_note_->set_text("");
  } else {
    device_note_->set_text(device->touchpad ? "Touchpad options below are stored for this device."
                                            : "This device is not a touchpad. Touchpad options stay off.");
  }
  const std::string id = device->xfconf_name;
  if (device->has_atom(kDeviceEnabled)) {
    const int on = store_.get_int("pointers", pointer_xinput_prop(id, kDeviceEnabled), 1);
    enabled_.set_active(on != 0);
  } else {
    enabled_.set_active(true);
  }
  const bool right = store_.get_bool("pointers", pointer_prop(id, "RightHanded"), true);
  right_handed_.set_active(right);
  left_handed_.set_active(!right);
  acceleration_.set_value(store_.get_double("pointers", pointer_prop(id, "Acceleration"), 5.0));
  threshold_.set_value(store_.get_int("pointers", pointer_prop(id, "Threshold"), 4));
  reverse_.set_active(store_.get_bool("pointers", pointer_prop(id, "ReverseScrolling"), false));
  tap_.set_active(store_.get_int("pointers", pointer_xinput_prop(id, kTap), 0) != 0);
  natural_.set_active(store_.get_int("pointers", pointer_xinput_prop(id, kNatural), 0) != 0);
  disable_typing_.set_active(
      store_.get_int("pointers", pointer_xinput_prop(id, kDisableTyping), 0) != 0);
  middle_.set_active(store_.get_int("pointers", pointer_xinput_prop(id, kMiddle), 0) != 0);
  const auto scroll = store_.get_ints("pointers", pointer_xinput_prop(id, kScrollMethod));
  std::string scroll_id = "two-finger";
  if (scroll.size() >= 2 && scroll[1] != 0) {
    scroll_id = "edge";
  } else if (scroll.size() >= 3 && scroll[2] != 0) {
    scroll_id = "button";
  } else if (scroll.size() >= 1 && scroll[0] == 0 && (scroll.size() < 2 || scroll[1] == 0)) {
    scroll_id = scroll.empty() ? "two-finger" : "none";
  }
  scroll_method_.set_active_id(scroll_id);
  const auto click = store_.get_ints("pointers", pointer_xinput_prop(id, kClickMethod));
  std::string click_id = "button-areas";
  if (click.size() >= 2 && click[1] != 0) {
    click_id = "clickfinger";
  } else if (click.size() >= 1 && click[0] == 0) {
    click_id = "none";
  }
  click_method_.set_active_id(click_id);
}

void MousePage::write_bool_atom(const char* atom, bool value) {
  if (current() == nullptr) {
    return;
  }
  store_.set_int("pointers", pointer_xinput_prop(current()->xfconf_name, atom), value ? 1 : 0);
}

void MousePage::write_scroll_method() {
  if (current() == nullptr) {
    return;
  }
  int two = 0;
  int edge = 0;
  int button = 0;
  const std::string id = scroll_method_.get_active_id();
  if (id == "two-finger") {
    two = 1;
  } else if (id == "edge") {
    edge = 1;
  } else if (id == "button") {
    button = 1;
  }
  store_.set_ints("pointers", pointer_xinput_prop(current()->xfconf_name, kScrollMethod),
                  {two, edge, button});
}

}  // namespace lcos
