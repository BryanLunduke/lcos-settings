// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/accessibility_page.hpp"
#include "i18n.hpp"

#include "main_window.hpp"
#include "ui_util.hpp"

#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>

namespace lcos {
namespace {

constexpr const char* kAccess = "accessibility";
constexpr const char* kSession = "xfce4-session";

void prepare_spin(Gtk::SpinButton& spin, double lower, double upper, double step) {
  spin.set_range(lower, upper);
  spin.set_increments(step, step * 10);
  spin.set_digits(0);
  spin.set_numeric(true);
}

}  // namespace

AccessibilityPage::AccessibilityPage(XfconfStore& store) : store_(store) {
  begin_mnemonic_page();
  assistive_.set_label(_("Enable assistive technologies"));
  sticky_.set_label(_("Use sticky keys"));
  sticky_lock_.set_label(_("Lock sticky keys"));
  sticky_two_.set_label(_("Disable sticky keys if two keys are pressed"));
  slow_.set_label(_("Use slow keys"));
  bounce_.set_label(_("Use bounce keys"));
  mouse_keys_.set_label(_("Use mouse emulation"));
  find_cursor_.set_label(_("Show the pointer location when Control is pressed"));
  prepare_spin(slow_delay_, 50, 1000, 10);
  prepare_spin(bounce_delay_, 50, 1000, 1);
  prepare_spin(mouse_delay_, 1, 1000, 10);
  prepare_spin(mouse_interval_, 10, 1000, 1);
  prepare_spin(mouse_time_, 100, 10000, 10);
  prepare_spin(mouse_speed_, 1, 2000, 10);
  prepare_spin(mouse_curve_, -1000, 1000, 10);

  pack_start(notebook_, Gtk::PACK_EXPAND_WIDGET);

  auto* technologies = make_vbox(8);
  technologies->set_border_width(0);
  // TEST-PASS L47: a card like the other tabs, and pointers to the
  // related settings on other pages instead of a near-empty page.
  FormGrid readers;
  readers.add_control(assistive_);
  readers.add_control(*make_note(_("Screen readers and magnifiers start the next time you log in.")));
  technologies->pack_start(*make_frame(_("Screen readers and magnifiers"), readers.grid()), Gtk::PACK_SHRINK);
  // The shortcuts share one width and sit in the control column.
  FormGrid related;
  auto same_width = Gtk::SizeGroup::create(Gtk::SIZE_GROUP_HORIZONTAL);
  struct Link {
    const char* label;
    const char* page;
    const char* tip;
  };
  const Link links[] = {
      {"Bigger text and high contrast…", "appearance", "Text size and style are on the Appearance page"},
      {"Zoom the desktop…", "window-tweaks/compositor", "Desktop zoom is on Window Manager Tweaks"},
      {"Pointer size and speed…", "mouse", "Pointer size and speed are on the Mouse page"},
      {"Key repeat…", "keyboard", "Key repeat is on the Keyboard page"},
  };
  for (const auto& link : links) {
    auto* button = Gtk::manage(new Gtk::Button(link.label));
    button->set_halign(Gtk::ALIGN_START);
    button->set_tooltip_text(link.tip);
    const std::string page = link.page;
    button->signal_clicked().connect([this, page] {
      if (auto* window = dynamic_cast<MainWindow*>(get_toplevel())) {
        window->show_page(page);
      }
    });
    same_width->add_widget(*button);
    related.add_control(*button);
  }
  technologies->pack_start(*make_frame(_("Related settings"), related.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*technologies), "Assistive Technologies");

  auto* keyboard = make_vbox(8);
  keyboard->set_border_width(0);
  // Sticky keys matches Slow keys and Bounce keys: the switch in the
  // control column and its options stepped in under it.
  FormGrid sticky_form;
  sticky_form.add_control(sticky_);
  sticky_form.add_control(sticky_lock_);
  sticky_form.add_control(sticky_two_);
  sticky_lock_.set_margin_start(kNestedIndent);
  sticky_two_.set_margin_start(kNestedIndent);
  keyboard->pack_start(*make_frame(_("Sticky keys"), sticky_form.grid()), Gtk::PACK_SHRINK);
  FormGrid slow_form(180);
  slow_form.add_control(slow_);
  slow_form.add(_("Acceptance delay (ms)"), slow_delay_);
  keyboard->pack_start(*make_frame(_("Slow keys"), slow_form.grid()), Gtk::PACK_SHRINK);
  FormGrid bounce_form(180);
  bounce_form.add_control(bounce_);
  bounce_form.add(_("Keystroke delay (ms)"), bounce_delay_);
  keyboard->pack_start(*make_frame(_("Bounce keys"), bounce_form.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*keyboard), "Keyboard");

  auto* mouse = make_vbox(8);
  mouse->set_border_width(0);
  FormGrid mouse_form(200);
  mouse_form.add_control(mouse_keys_);
  mouse_form.add(_("Acceleration delay (ms)"), mouse_delay_);
  mouse_form.add(_("Repeat interval (ms)"), mouse_interval_);
  mouse_form.add(_("Acceleration time (ms)"), mouse_time_);
  mouse_form.add(_("Maximum speed (pixels/sec)"), mouse_speed_);
  mouse_form.add(_("Acceleration profile"), mouse_curve_);
  // The explanations are notes inside their cards, like the other pages.
  mouse_form.add_full(*make_note(_("The pointer can be moved with the numeric keypad.")));
  mouse->pack_start(*make_frame(_("Mouse emulation"), mouse_form.grid()), Gtk::PACK_SHRINK);
  FormGrid find_form;
  find_form.add_control(find_cursor_);
  find_form.add_control(*make_note(
      _("Shows where the pointer is. This is the Find Cursor option from the accessibility dialog.")));
  mouse->pack_start(*make_frame(_("Find the pointer"), find_form.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*mouse), "Mouse");

  assistive_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kSession, "/general/StartAssistiveTechnologies", assistive_.get_active());
  });
  auto bind_bool = [this](Gtk::CheckButton& check, const char* prop) {
    check.signal_toggled().connect([this, &check, prop] {
      if (freeze_ > 0) {
        return;
      }
      store_.set_bool(kAccess, prop, check.get_active());
    });
  };
  auto bind_int = [this](Gtk::SpinButton& spin, const char* prop) {
    spin.signal_value_changed().connect([this, &spin, prop] {
      if (freeze_ > 0) {
        return;
      }
      store_.set_int(kAccess, prop, spin.get_value_as_int());
    });
  };
  sticky_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kAccess, "/StickyKeys", sticky_.get_active());
    sticky_lock_.set_sensitive(sticky_.get_active());
    sticky_two_.set_sensitive(sticky_.get_active());
  });
  bind_bool(sticky_lock_, "/StickyKeys/LatchToLock");
  bind_bool(sticky_two_, "/StickyKeys/TwoKeysDisable");
  slow_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kAccess, "/SlowKeys", slow_.get_active());
    slow_delay_.set_sensitive(slow_.get_active());
  });
  bind_int(slow_delay_, "/SlowKeys/Delay");
  bounce_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kAccess, "/BounceKeys", bounce_.get_active());
    bounce_delay_.set_sensitive(bounce_.get_active());
  });
  bind_int(bounce_delay_, "/BounceKeys/Delay");
  mouse_keys_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kAccess, "/MouseKeys", mouse_keys_.get_active());
    const bool on = mouse_keys_.get_active();
    mouse_delay_.set_sensitive(on);
    mouse_interval_.set_sensitive(on);
    mouse_time_.set_sensitive(on);
    mouse_speed_.set_sensitive(on);
    mouse_curve_.set_sensitive(on);
  });
  bind_int(mouse_delay_, "/MouseKeys/Delay");
  bind_int(mouse_interval_, "/MouseKeys/Interval");
  bind_int(mouse_time_, "/MouseKeys/TimeToMax");
  bind_int(mouse_speed_, "/MouseKeys/MaxSpeed");
  bind_int(mouse_curve_, "/MouseKeys/Curve");
  bind_bool(find_cursor_, "/FindCursor");

  load();
}

void AccessibilityPage::load() {
  Freeze freeze(freeze_);
  assistive_.set_active(store_.get_bool(kSession, "/general/StartAssistiveTechnologies", false));
  sticky_.set_active(store_.get_bool(kAccess, "/StickyKeys", false));
  sticky_lock_.set_active(store_.get_bool(kAccess, "/StickyKeys/LatchToLock", false));
  sticky_two_.set_active(store_.get_bool(kAccess, "/StickyKeys/TwoKeysDisable", false));
  sticky_lock_.set_sensitive(sticky_.get_active());
  sticky_two_.set_sensitive(sticky_.get_active());
  slow_.set_active(store_.get_bool(kAccess, "/SlowKeys", false));
  slow_delay_.set_value(store_.get_int(kAccess, "/SlowKeys/Delay", 500));
  slow_delay_.set_sensitive(slow_.get_active());
  bounce_.set_active(store_.get_bool(kAccess, "/BounceKeys", false));
  bounce_delay_.set_value(store_.get_int(kAccess, "/BounceKeys/Delay", 500));
  bounce_delay_.set_sensitive(bounce_.get_active());
  mouse_keys_.set_active(store_.get_bool(kAccess, "/MouseKeys", false));
  mouse_delay_.set_value(store_.get_int(kAccess, "/MouseKeys/Delay", 150));
  mouse_interval_.set_value(store_.get_int(kAccess, "/MouseKeys/Interval", 20));
  mouse_time_.set_value(store_.get_int(kAccess, "/MouseKeys/TimeToMax", 3000));
  mouse_speed_.set_value(store_.get_int(kAccess, "/MouseKeys/MaxSpeed", 1000));
  mouse_curve_.set_value(store_.get_int(kAccess, "/MouseKeys/Curve", 0));
  const bool mouse = mouse_keys_.get_active();
  mouse_delay_.set_sensitive(mouse);
  mouse_interval_.set_sensitive(mouse);
  mouse_time_.set_sensitive(mouse);
  mouse_speed_.set_sensitive(mouse);
  mouse_curve_.set_sensitive(mouse);
  find_cursor_.set_active(store_.get_bool(kAccess, "/FindCursor", false));
}

void AccessibilityPage::on_page_shown() { load(); }

void AccessibilityPage::prepare_screenshot(int index) {
  if (index >= 0 && index < notebook_.get_n_pages()) {
    notebook_.set_current_page(index);
  }
}

std::string AccessibilityPage::screenshot_suffix(int index) const {
  switch (index) {
    case 0:
      return "technologies";
    case 1:
      return "keyboard";
    case 2:
      return "mouse";
    default:
      return {};
  }
}

}  // namespace lcos
