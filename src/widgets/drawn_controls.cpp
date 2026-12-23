// SPDX-License-Identifier: GPL-3.0-or-later

#include "widgets/drawn_controls.hpp"

#include <gtk/gtk.h>

#include <gdkmm/general.h>
#include <glibmm/main.h>
#include <atkmm/object.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/window.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stackswitcher.h>
#include <gtkmm/settings.h>
#include <gtkmm/switch.h>
#include <gtkmm/treeview.h>
#include <gtkmm/viewport.h>

#include <algorithm>
#include <string>
#include <cmath>

namespace lcos {
namespace {

constexpr double kPi = 3.141592653589793;

struct SwitchPaint {
  double shown = 0;
  guint timer = 0;
};

void free_switch_paint(gpointer data) {
  auto* paint = static_cast<SwitchPaint*>(data);
  if (paint != nullptr && paint->timer != 0) {
    g_source_remove(paint->timer);
  }
  delete paint;
}

// Dark style: Command Center draws its switches and combo boxes itself, so
// the colours below are fixed. In a dark GTK style (Dark style, LCOS
// Clearlooks Dark) the blue accents use the dark theme's steel grey
// highlight instead. Light styles keep the original colours exactly.
bool style_is_dark(Gtk::Widget& widget) {
  Glib::ustring theme;
  if (auto settings = Gtk::Settings::get_default()) {
    theme = settings->property_gtk_theme_name().get_value();
  }
  Glib::ustring lower = theme.lowercase();
  if (lower.find("dark") != Glib::ustring::npos) {
    return true;
  }
  Gdk::RGBA bg;
  if (widget.get_style_context()->lookup_color("theme_bg_color", bg)) {
    const double lum = 0.299 * bg.get_red() + 0.587 * bg.get_green() + 0.114 * bg.get_blue();
    return lum < 0.5;
  }
  return false;
}

void rounded_rect(const Cairo::RefPtr<Cairo::Context>& cr, double x, double y, double w, double h,
                  double radius) {
  radius = std::min(radius, std::min(w, h) / 2.0);
  cr->begin_new_sub_path();
  cr->arc(x + w - radius, y + radius, radius, -kPi / 2.0, 0);
  cr->arc(x + w - radius, y + h - radius, radius, 0, kPi / 2.0);
  cr->arc(x + radius, y + h - radius, radius, kPi / 2.0, kPi);
  cr->arc(x + radius, y + radius, radius, kPi, 3.0 * kPi / 2.0);
  cr->close_path();
}

bool widget_focused(Gtk::Widget& widget) {
  const auto flags = widget.get_state_flags();
  if ((flags & Gtk::STATE_FLAG_FOCUSED) != static_cast<Gtk::StateFlags>(0)) {
    return true;
  }
  if (widget.has_focus() || widget.is_focus()) {
    return true;
  }
  if (auto* top = dynamic_cast<Gtk::Window*>(widget.get_toplevel())) {
    if (Gtk::Widget* focus = top->get_focus()) {
      if (focus == &widget || widget.is_ancestor(*focus) || focus->is_ancestor(widget)) {
        return true;
      }
    }
  }
  bool focused = false;
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    container->forall([&](Gtk::Widget& child) {
      if (!focused && widget_focused(child)) {
        focused = true;
      }
    });
  }
  return focused;
}

void stroke_focus_ring(const Cairo::RefPtr<Cairo::Context>& cr, double x, double y, double w,
                       double h, double radius, bool dark = false) {
  rounded_rect(cr, x, y, w, h, radius);
  cr->set_source_rgba(1, 1, 1, 0.9);
  cr->set_line_width(3.0);
  cr->stroke();
  rounded_rect(cr, x + 1.2, y + 1.2, w - 2.4, h - 2.4, std::max(1.0, radius - 1.2));
  if (dark) {
    cr->set_source_rgb(0x5e / 255.0, 0x68 / 255.0, 0x70 / 255.0);
  } else {
    cr->set_source_rgb(0.22, 0.40, 0.62);
  }
  cr->set_line_width(2.0);
  cr->stroke();
}

void fade_combo_children(Gtk::ComboBox& combo) {
  if (combo.get_data("lcos-combo-faded") != nullptr) {
    return;
  }
  combo.set_data("lcos-combo-faded", combo.gobj());
  combo.forall ([](Gtk::Widget& child) { child.set_opacity(0); });
}

bool draw_switch(Gtk::Switch& sw, const Cairo::RefPtr<Cairo::Context>& cr) {
  auto* paint = static_cast<SwitchPaint*>(sw.get_data("lcos-switch-paint"));
  if (paint == nullptr) {
    return false;
  }
  const double width = std::max(1, sw.get_allocated_width());
  const double height = std::max(1, sw.get_allocated_height());
  const double t = std::clamp(paint->shown, 0.0, 1.0);
  const bool enabled = sw.is_sensitive();
  cr->save();
  if (!enabled) {
    cr->push_group();
  }
  const double track_r = height / 2.0;
  rounded_rect(cr, 0.5, 0.5, width - 1, height - 1, track_r);
  const double off_r = 217.0 / 255.0;
  const double off_g = 214.0 / 255.0;
  const double off_b = 210.0 / 255.0;
  const bool dark = style_is_dark(sw);
  // On: LCOS blue #7ea3d4, or the steel grey highlight #7d8a96 in dark style.
  const double on_r = (dark ? 125.0 : 126.0) / 255.0;
  const double on_g = (dark ? 138.0 : 163.0) / 255.0;
  const double on_b = (dark ? 150.0 : 212.0) / 255.0;
  cr->set_source_rgb(off_r + (on_r - off_r) * t, off_g + (on_g - off_g) * t,
                     off_b + (on_b - off_b) * t);
  cr->fill_preserve();
  if (dark) {
    // On border: steel grey darkened to 75%, like the blue border was.
    cr->set_source_rgb(t > 0.5 ? 94.0 / 255.0 : 143.0 / 255.0,
                       t > 0.5 ? 104.0 / 255.0 : 138.0 / 255.0,
                       t > 0.5 ? 112.0 / 255.0 : 132.0 / 255.0);
  } else {
    cr->set_source_rgb(t > 0.5 ? 82.0 / 255.0 : 143.0 / 255.0,
                       t > 0.5 ? 121.0 / 255.0 : 138.0 / 255.0,
                       t > 0.5 ? 173.0 / 255.0 : 132.0 / 255.0);
  }
  cr->set_line_width(1);
  cr->stroke();

  const double pad = 2.0;
  const double knob = std::max(4.0, height - pad * 2.0);
  const double x = pad + t * (width - knob - pad * 2.0);
  const double y = (height - knob) / 2.0;
  cr->arc(x + knob / 2.0, y + knob / 2.0, knob / 2.0 - 0.5, 0, 2 * kPi);
  cr->set_source_rgb(1, 1, 1);
  cr->fill_preserve();
  cr->set_source_rgba(0, 0, 0, 0.22);
  cr->set_line_width(1);
  cr->stroke();
  if (widget_focused(sw)) {
    // The blue ring disappears on a switch that is on. Draw a light ring
    // against the blue track, and the usual blue ring against the grey one.
    if (t > 0.45) {
      rounded_rect(cr, 1.0, 1.0, width - 2.0, height - 2.0, track_r);
      cr->set_source_rgb(1, 1, 1);
      cr->set_line_width(2.6);
      cr->stroke();
      rounded_rect(cr, 2.4, 2.4, width - 4.8, height - 4.8, std::max(1.0, track_r - 2.0));
      cr->set_source_rgb(0.12, 0.16, 0.22);
      cr->set_line_width(1.2);
      cr->stroke();
    } else {
      stroke_focus_ring(cr, 1.0, 1.0, width - 2.0, height - 2.0, track_r, dark);
    }
  }
  if (!enabled) {
    cr->pop_group_to_source();
    cr->paint_with_alpha(0.55);
  }
  cr->restore();
  return true;
}

void animate_switch(Gtk::Switch& sw) {
  auto* paint = static_cast<SwitchPaint*>(sw.get_data("lcos-switch-paint"));
  if (paint == nullptr) {
    return;
  }
  const double target = sw.get_active() ? 1.0 : 0.0;
  if (std::fabs(paint->shown - target) < 0.02) {
    paint->shown = target;
    if (paint->timer != 0) {
      g_source_remove(paint->timer);
      paint->timer = 0;
    }
    sw.queue_draw();
    return;
  }
  if (paint->timer != 0) {
    return;
  }
  paint->timer = g_timeout_add(16, [](gpointer data) -> gboolean {
    auto* widget = static_cast<Gtk::Switch*>(data);
    auto* state = static_cast<SwitchPaint*>(widget->get_data("lcos-switch-paint"));
    if (state == nullptr) {
      return G_SOURCE_REMOVE;
    }
    const double target = widget->get_active() ? 1.0 : 0.0;
    state->shown += (target - state->shown) * 0.45;
    if (std::fabs(state->shown - target) < 0.02) {
      state->shown = target;
      state->timer = 0;
      widget->queue_draw();
      return G_SOURCE_REMOVE;
    }
    widget->queue_draw();
    return G_SOURCE_CONTINUE;
  }, &sw);
}

void install_switch(Gtk::Switch& sw) {
  if (sw.get_data("lcos-switch-paint") != nullptr) {
    return;
  }
  auto* paint = new SwitchPaint;
  paint->shown = sw.get_active() ? 1.0 : 0.0;
  sw.set_data("lcos-switch-paint", paint, free_switch_paint);
  sw.set_size_request(46, 22);
  sw.signal_state_flags_changed().connect([&sw](Gtk::StateFlags) { sw.queue_draw(); });
  sw.signal_style_updated().connect([&sw] { sw.queue_draw(); });
  sw.property_active().signal_changed().connect([&sw] { animate_switch(sw); });
  sw.signal_draw().connect(
      [&sw](const Cairo::RefPtr<Cairo::Context>& cr) { return draw_switch(sw, cr); }, false);
}

bool draw_combo(Gtk::ComboBox& combo, const Cairo::RefPtr<Cairo::Context>& cr) {
  fade_combo_children(combo);
  const double width = std::max(1, combo.get_allocated_width());
  const double height = std::max(1, combo.get_allocated_height());
  const bool enabled = combo.is_sensitive();
  const bool focused = widget_focused(combo);
  Gdk::RGBA base;
  Gdk::RGBA text_color;
  Gdk::RGBA fg;
  base.set_rgba(1, 1, 1, 1);
  text_color.set_rgba(0.1, 0.1, 0.1, 1);
  fg.set_rgba(0.45, 0.43, 0.4, 1);
  auto style = combo.get_style_context();
  style->lookup_color("theme_base_color", base);
  style->lookup_color("theme_text_color", text_color);
  style->lookup_color("theme_fg_color", fg);
  if (!enabled) {
    text_color.set_alpha(0.55);
  }
  cr->save();
  rounded_rect(cr, 0.5, 0.5, width - 1, height - 1, 4);
  auto fill = Cairo::LinearGradient::create(0, 0, 0, height);
  const double dim = enabled ? 0.0 : 0.18;
  auto mix = [](double from, double toward, double amount) {
    return from + (toward - from) * amount;
  };
  fill->add_color_stop_rgb(0, mix(base.get_red(), fg.get_red(), dim),
                           mix(base.get_green(), fg.get_green(), dim),
                           mix(base.get_blue(), fg.get_blue(), dim));
  fill->add_color_stop_rgb(1, mix(base.get_red(), fg.get_red(), dim + 0.06),
                           mix(base.get_green(), fg.get_green(), dim + 0.06),
                           mix(base.get_blue(), fg.get_blue(), dim + 0.06));
  cr->set_source(fill);
  cr->fill_preserve();
  const bool dark = style_is_dark(combo);
  if (focused) {
    if (dark) {
      cr->set_source_rgb(0x5e / 255.0, 0x68 / 255.0, 0x70 / 255.0);
    } else {
      cr->set_source_rgb(0.22, 0.40, 0.62);
    }
    cr->set_line_width(2.4);
  } else {
    cr->set_source_rgb(155.0 / 255.0, 150.0 / 255.0, 143.0 / 255.0);
    cr->set_line_width(1);
  }
  cr->stroke();
  if (focused) {
    stroke_focus_ring(cr, 2.0, 2.0, width - 4.0, height - 4.0, 3.0, dark);
  }

  const double chevron_x = width - 16;
  const double chevron_y = height / 2.0;
  cr->set_line_width(1.6);
  cr->set_line_cap(Cairo::LINE_CAP_ROUND);
  cr->set_line_join(Cairo::LINE_JOIN_ROUND);
  cr->move_to(chevron_x - 4, chevron_y - 2);
  cr->line_to(chevron_x, chevron_y + 2.5);
  cr->line_to(chevron_x + 4, chevron_y - 2);
  cr->set_source_rgba(text_color.get_red(), text_color.get_green(), text_color.get_blue(),
                      enabled ? 0.9 : 0.45);
  cr->stroke();

  Glib::ustring text;
  if (auto* labeled = dynamic_cast<Gtk::ComboBoxText*>(&combo)) {
    text = labeled->get_active_text();
  }
  if (!text.empty()) {
    auto layout = combo.create_pango_layout(text);
    const int text_width = static_cast<int>(std::max(8.0, width - 36.0) * PANGO_SCALE);
    layout->set_ellipsize(Pango::ELLIPSIZE_END);
    layout->set_width(text_width);
    int unused = 0;
    int text_height = 0;
    layout->get_pixel_size(unused, text_height);
    cr->move_to(10, std::max(0.0, (height - text_height) / 2.0));
    cr->set_source_rgba(text_color.get_red(), text_color.get_green(), text_color.get_blue(),
                        enabled ? 1.0 : 0.55);
    layout->show_in_cairo_context(cr);
  }
  cr->restore();
  return true;
}

// GTK 3 places a combo box popup from the combo's allocation, but treats
// that allocation as coordinates inside the combo's GdkWindow. A combo has
// no window of its own, so when its parent is not at the left edge of the
// toplevel window the popup lands too far left: on the Display page the
// Resolution list opened beside its box instead of under it
// (BryanLunduke/LCOS#221). Move the popup sideways so its left edge lines
// up with the combo box. The vertical placement GTK chose is kept.
void align_combo_popup(Gtk::ComboBox& combo) {
  Gtk::Widget* top = combo.get_toplevel();
  if (top == nullptr || !combo.get_realized() || !top->get_window()) {
    return;
  }
  int combo_x = 0;
  int combo_y = 0;
  if (!combo.translate_coordinates(*top, 0, 0, combo_x, combo_y)) {
    return;
  }
  int origin_x = 0;
  int origin_y = 0;
  top->get_window()->get_origin(origin_x, origin_y);
  int want_x = origin_x + combo_x;

  Gtk::Window* popup = nullptr;
  for (const auto& window : Gtk::Window::list_toplevels()) {
    if (window == nullptr || !window->get_visible()) {
      continue;
    }
    if (std::string(gtk_widget_get_name(GTK_WIDGET(window->gobj()))) !=
        "gtk-combobox-popup-window") {
      continue;
    }
    // Only the popup that belongs to this combo box.
    if (window->get_transient_for() && window->get_transient_for()->gobj() != GTK_WINDOW(top->gobj())) {
      continue;
    }
    if (popup != nullptr) {
      return;  // more than one open; leave GTK's placement alone
    }
    popup = window;
  }
  if (popup == nullptr) {
    return;
  }
  if (combo.get_direction() == Gtk::TEXT_DIR_RTL) {
    want_x += combo.get_allocated_width() - popup->get_allocated_width();
  }
  int x = 0;
  int y = 0;
  popup->get_position(x, y);
  if (std::abs(x - want_x) <= 1) {
    return;
  }
  popup->move(want_x, y);
}


struct Realign {
  gpointer combo;
  int tries;
};

void finish_realign(Realign* r) {
  if (r->combo != nullptr) {
    g_object_remove_weak_pointer(G_OBJECT(r->combo), &r->combo);
    r->combo = nullptr;
  }
  delete r;
}

gboolean realign_later(gpointer data) {
  auto* r = static_cast<Realign*>(data);
  if (r->combo == nullptr || !GTK_IS_COMBO_BOX(r->combo)) {
    finish_realign(r);
    return G_SOURCE_REMOVE;
  }
  Gtk::ComboBox* combo = Glib::wrap(GTK_COMBO_BOX(r->combo), false);
  if (combo != nullptr && combo->get_mapped()) {
    align_combo_popup(*combo);
  }
  if (--r->tries > 0) {
    return G_SOURCE_CONTINUE;
  }
  finish_realign(r);
  return G_SOURCE_REMOVE;
}

void on_combo_popup(GtkComboBox* widget, gpointer) {
  Gtk::ComboBox* combo = Glib::wrap(widget, false);
  if (combo != nullptr && combo->get_mapped()) {
    align_combo_popup(*combo);
    // GTK (or the window manager) can move the popup again after the
    // "popup" signal returns, so check it a few more times while it is open.
    // A weak pointer drops the combo if the window closes during those 300 ms.
    auto* later = new Realign{widget, 10};
    g_object_add_weak_pointer(G_OBJECT(widget), &later->combo);
    g_timeout_add(30, realign_later, later);
  }
}

void install_combo(Gtk::ComboBox& combo) {
  if (combo.get_data("lcos-combo-draw") != nullptr) {
    return;
  }
  combo.set_data("lcos-combo-draw", combo.gobj());
  combo.set_can_focus(true);
  combo.set_size_request(-1, 28);
  gtk_combo_box_set_popup_fixed_width(combo.gobj(), TRUE);
  for (auto* cell : combo.get_cells()) {
    if (auto* text = dynamic_cast<Gtk::CellRendererText*>(cell)) {
      text->property_ellipsize() = Pango::ELLIPSIZE_END;
      if (text->property_max_width_chars() < 0) {
        text->property_width_chars() = 12;
        text->property_max_width_chars() = 24;
      }
    }
  }
  if (auto accessible = combo.get_accessible()) {
    accessible->set_role(Atk::ROLE_COMBO_BOX);
  }
  combo.signal_state_flags_changed().connect([&combo](Gtk::StateFlags) { combo.queue_draw(); });
  combo.signal_changed().connect([&combo] { combo.queue_draw(); });
  // TEST-PASS L42/L44: the text is drawn here, in the widget's own font,
  // so ask for the width that text needs (up to 320 px) rather than rely on
  // the cell's character estimate, which cut off "Monitor with the mouse
  // pointer" with room to spare. The request only grows.
  auto fit_text = [&combo] {
    auto* labeled = dynamic_cast<Gtk::ComboBoxText*>(&combo);
    if (labeled == nullptr) {
      return;
    }
    const Glib::ustring text = labeled->get_active_text();
    if (text.empty()) {
      return;
    }
    int text_width = 0;
    int text_height = 0;
    combo.create_pango_layout(text)->get_pixel_size(text_width, text_height);
    const int want = std::min(320, text_width + 48);
    int request_width = -1;
    int request_height = -1;
    combo.get_size_request(request_width, request_height);
    if (want > request_width) {
      combo.set_size_request(want, request_height);
    }
  };
  combo.signal_changed().connect(fit_text);
  combo.signal_style_updated().connect(fit_text);
  combo.signal_realize().connect(fit_text);
  combo.signal_map().connect(fit_text);
  // gtkmm does not wrap the "popup" signal. GTK positions the popup while
  // it handles that signal, so line the popup up once it is done.
  g_signal_connect_after(combo.gobj(), "popup", G_CALLBACK(on_combo_popup), nullptr);
  fit_text();
  combo.signal_draw().connect(
      [&combo](const Cairo::RefPtr<Cairo::Context>& cr) { return draw_combo(combo, cr); }, false);
}

void dress_scroll(Gtk::ScrolledWindow& scroll) {
  Gtk::Widget* child = scroll.get_child();
  if (auto* viewport = dynamic_cast<Gtk::Viewport*>(child)) {
    child = viewport->get_child();
  }
  if (dynamic_cast<Gtk::TreeView*>(child) != nullptr) {
    scroll.set_shadow_type(Gtk::SHADOW_NONE);
    scroll.get_style_context()->add_class("lcos-list");
  }
}

void dress(Gtk::Widget& widget) {
  if (GTK_IS_FILE_CHOOSER_BUTTON(widget.gobj())) {
    return;
  }
  if (auto* combo = dynamic_cast<Gtk::ComboBox*>(&widget)) {
    install_combo(*combo);
  }
  if (auto* sw = dynamic_cast<Gtk::Switch*>(&widget)) {
    install_switch(*sw);
  }
  if (auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(&widget)) {
    dress_scroll(*scroll);
  }
  if (auto* switcher = dynamic_cast<Gtk::StackSwitcher*>(&widget)) {
    switcher->get_style_context()->add_class("lcos-sections");
  }
}

gboolean on_realize(GSignalInvocationHint*, guint, const GValue* values, gpointer) {
  auto* gwidget = GTK_WIDGET(g_value_get_object(values));
  if (gwidget == nullptr) {
    return TRUE;
  }
  if (GTK_IS_FILE_CHOOSER_BUTTON(gwidget)) {
    return TRUE;
  }
  if (!GTK_IS_COMBO_BOX(gwidget) && !GTK_IS_SWITCH(gwidget) && !GTK_IS_SCROLLED_WINDOW(gwidget) &&
      !GTK_IS_STACK_SWITCHER(gwidget)) {
    return TRUE;
  }
  if (auto* widget = Glib::wrap(gwidget)) {
    dress(*widget);
  }
  return TRUE;
}

}  // namespace

void install_drawn_controls() {
  static bool installed = false;
  if (installed) {
    return;
  }
  installed = true;
  g_signal_add_emission_hook(g_signal_lookup("realize", GTK_TYPE_WIDGET), 0, on_realize, nullptr,
                             nullptr);
}

}  // namespace lcos
