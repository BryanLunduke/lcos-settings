// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/appearance_page.hpp"
#include "i18n.hpp"

#include "logic/font_spec.hpp"
#include "logic/helper_status.hpp"
#include "logic/dark_style.hpp"
#include "logic/themes.hpp"
#include "ui_util.hpp"

#include <cmath>

#include <pango/pangocairo.h>

#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/overlay.h>
#include <gtkmm/scrolledwindow.h>

#include <algorithm>
#include <cctype>
#include <memory>

namespace lcos {
namespace {

bool name_is_dark(const std::string& text) {
  std::string lower = text;
  for (char& c : lower) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return lower.find("dark") != std::string::npos;
}

bool name_is_contrast(const std::string& text) {
  std::string lower = text;
  for (char& c : lower) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return lower.find("contrast") != std::string::npos;
}

class StyleSwatch : public Gtk::DrawingArea {
 public:
  StyleSwatch(bool dark, bool contrast) : dark_(dark), contrast_(contrast) {
    set_size_request(-1, 88);
  }

 protected:
  bool on_draw(const Cairo::RefPtr<Cairo::Context>& cr) override {
    const double w = std::max(1, get_allocated_width());
    const double h = std::max(1, get_allocated_height());
    const double bg_r = contrast_ ? 0 : (dark_ ? 0.16 : 0.93);
    const double bg_g = contrast_ ? 0 : (dark_ ? 0.17 : 0.92);
    const double bg_b = contrast_ ? 0 : (dark_ ? 0.19 : 0.90);
    const double fg = contrast_ ? 1.0 : (dark_ ? 0.90 : 0.16);
    const double bar = contrast_ ? 0.05 : (dark_ ? 0.28 : 0.55);
    cr->set_source_rgb(bg_r, bg_g, bg_b);
    cr->rectangle(0, 0, w, h);
    cr->fill();
    cr->set_source_rgb(bar, dark_ ? 0.42 : 0.68, dark_ ? 0.62 : 0.82);
    cr->rectangle(0, 0, w, 14);
    cr->fill();
    cr->set_source_rgba(fg, fg, fg, dark_ ? 0.35 : 0.18);
    cr->rectangle(8, 26, 36, 8);
    cr->fill();
    cr->rectangle(8, 40, 28, 8);
    cr->fill();
    cr->set_source_rgba(fg, fg, fg, dark_ ? 0.55 : 0.28);
    cr->rectangle(52, 28, w - 64, 6);
    cr->fill();
    cr->rectangle(52, 40, w - 80, 6);
    cr->fill();
    cr->rectangle(52, 52, w - 96, 6);
    cr->fill();
    cr->set_source_rgb(dark_ ? 0.45 : 0.55, dark_ ? 0.62 : 0.72, dark_ ? 0.78 : 0.84);
    cr->rectangle(w - 48, h - 22, 36, 12);
    cr->fill();
    return true;
  }

 private:
  bool dark_ = false;
  bool contrast_ = false;
};

Gtk::Button* make_card(Gtk::Widget& body, const Glib::ustring& title, const Glib::ustring& meta,
                       bool selected) {
  auto* button = Gtk::manage(new Gtk::Button());
  button->set_relief(Gtk::RELIEF_NONE);
  button->get_style_context()->add_class("lcos-tcard");
  if (selected) {
    button->get_style_context()->add_class("lcos-tcard-selected");
  }
  auto* wrap = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  body.set_hexpand(true);
  wrap->pack_start(body, Gtk::PACK_SHRINK);
  auto* cap = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  cap->set_margin_top(6);
  auto* name = Gtk::manage(new Gtk::Label(title));
  name->set_halign(Gtk::ALIGN_START);
  name->set_valign(Gtk::ALIGN_START);
  name->set_xalign(0);
  name->set_line_wrap(true);
  name->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  name->set_width_chars(12);
  name->set_max_width_chars(18);
  name->set_ellipsize(Pango::ELLIPSIZE_NONE);
  // A wrapped caption has no natural height until this is set. Two lines
  // cover the narrow scale-2 cards; a longer name grows past that below.
  name->set_lines(2);
  name->set_hexpand(true);
  auto pending = std::make_shared<bool>(false);
  name->signal_size_allocate().connect([name, pending](Gtk::Allocation&) {
    if (*pending || name->get_allocated_width() < 8) {
      return;
    }
    *pending = true;
    Glib::signal_idle().connect(sigc::track_object([name, pending]() {
      *pending = false;
      if (name->get_allocated_width() < 8) {
        return false;
      }
      // Measure a fresh layout. The label's own layout is capped at the
      // line count already set, so it cannot tell us that another line is needed.
      auto layout = name->create_pango_layout(name->get_text());
      layout->set_width(name->get_allocated_width() * PANGO_SCALE);
      layout->set_wrap(Pango::WRAP_WORD_CHAR);
      const int counted = std::max(1, layout->get_line_count());
      const int lines = std::max(2, counted);
      int text_w = 0;
      int text_h = 0;
      layout->get_pixel_size(text_w, text_h);
      int line_h = text_h;
      if (counted > 0) {
        if (auto line = layout->get_line(0)) {
          Pango::Rectangle ink;
          Pango::Rectangle logical;
          line->get_pixel_extents(ink, logical);
          if (logical.get_height() > 0) {
            line_h = logical.get_height();
          }
        }
      }
      const int need = std::max(text_h, line_h * lines);
      if (name->get_lines() != lines) {
        name->set_lines(lines);
      }
      int req_w = 0;
      int req_h = 0;
      name->get_size_request(req_w, req_h);
      if (need > 0 && req_h < need) {
        name->set_size_request(-1, need);
      }
      return false;
    }, *name));
  });
  cap->pack_start(*name, Gtk::PACK_EXPAND_WIDGET);
  cap->set_margin_bottom(2);
  if (!meta.empty()) {
    auto* note = Gtk::manage(new Gtk::Label(meta));
    note->get_style_context()->add_class("lcos-faint");
    note->set_halign(Gtk::ALIGN_END);
    cap->pack_start(*note, Gtk::PACK_SHRINK);
  }
  wrap->pack_start(*cap, Gtk::PACK_SHRINK);
  auto* overlay = Gtk::manage(new Gtk::Overlay());
  overlay->add(*wrap);
  if (selected) {
    auto* badge = Gtk::manage(new Gtk::Label());
    badge->set_text("✓");
    badge->get_style_context()->add_class("lcos-check");
    badge->set_halign(Gtk::ALIGN_END);
    badge->set_valign(Gtk::ALIGN_START);
    badge->set_margin_top(2);
    badge->set_margin_end(2);
    overlay->add_overlay(*badge);
  }
  button->add(*overlay);
  return button;
}

void clear_flow(Gtk::FlowBox& flow) {
  std::vector<Gtk::Widget*> children;
  flow.foreach ([&](Gtk::Widget& child) { children.push_back(&child); });
  for (auto* child : children) {
    flow.remove(*child);
    delete child;
  }
}

}  // namespace

AppearancePage::AppearancePage(XfconfStore& store)
    : store_(store), size_buttons_(Gtk::ORIENTATION_HORIZONTAL, 0) {
  begin_mnemonic_page();
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  auto* page = make_vbox(4);
  page->set_border_width(0);
  scroll->add(*page);
  pack_start(*scroll, Gtk::PACK_EXPAND_WIDGET);

  auto* style = make_vbox(8);
  style_cards_.set_selection_mode(Gtk::SELECTION_NONE);
  set_accessible_name(style_cards_, "Styles");
  style_cards_.set_homogeneous(true);
  style_cards_.set_column_spacing(12);
  style_cards_.set_row_spacing(12);
  style_cards_.set_min_children_per_line(1);
  style_cards_.set_max_children_per_line(3);
  style->pack_start(style_cards_, Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Style"), *style), Gtk::PACK_SHRINK);

  auto* icons = make_vbox(8);
  icon_cards_.set_selection_mode(Gtk::SELECTION_NONE);
  set_accessible_name(icon_cards_, "Icon themes");
  icon_cards_.set_homogeneous(true);
  icon_cards_.set_column_spacing(12);
  icon_cards_.set_row_spacing(12);
  icon_cards_.set_min_children_per_line(1);
  icon_cards_.set_max_children_per_line(2);
  icons->pack_start(icon_cards_, Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Icons"), *icons), Gtk::PACK_SHRINK);

  auto* fonts = make_vbox(8);
  font_cards_.set_selection_mode(Gtk::SELECTION_NONE);
  set_accessible_name(font_cards_, "Fonts");
  font_cards_.set_homogeneous(true);
  font_cards_.set_column_spacing(12);
  font_cards_.set_row_spacing(12);
  font_cards_.set_min_children_per_line(1);
  font_cards_.set_max_children_per_line(4);
  fonts->pack_start(font_cards_, Gtk::PACK_SHRINK);
  size_buttons_.get_style_context()->add_class("lcos-linked");
  size_buttons_.set_halign(Gtk::ALIGN_START);
  const int sizes[] = {9, 10, 11, 12};
  for (int i = 0; i < 4; ++i) {
    auto* button = Gtk::manage(new Gtk::Button(std::to_string(sizes[i])));
    font_size_buttons_[i] = button;
    button->signal_clicked().connect([this, size = sizes[i]] { set_default_size(size); });
    size_buttons_.pack_start(*button, Gtk::PACK_SHRINK);
  }
  auto* size_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  size_line->pack_start(size_buttons_, Gtk::PACK_SHRINK);
  auto* more = Gtk::manage(new Gtk::Button("Fonts…"));
  more->set_halign(Gtk::ALIGN_END);
  more->signal_clicked().connect(sigc::mem_fun(*this, &AppearancePage::show_font_dialog));
  size_line->pack_end(*more, Gtk::PACK_SHRINK);
  fonts->pack_start(*size_line, Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Fonts"), *fonts), Gtk::PACK_SHRINK);

  auto* borders = make_vbox(8);
  FormGrid border_form;
  border_form.add(_("Window manager"), xfwm_theme_);
  sync_themes_.set_label(_("Use the widget theme for window borders when it includes one"));
  border_form.add_control(sync_themes_);
  borders->pack_start(border_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Window borders"), *borders), Gtk::PACK_SHRINK);

  title_align_.append("left", _("Left"));
  title_align_.append("center", _("Center"));
  title_align_.append("right", _("Right"));

  auto* rendering = make_vbox(8);
  antialias_.append("-1", _("Default"));
  antialias_.append("1", _("Enabled"));
  antialias_.append("0", _("Disabled"));
  hinting_.append("hintnone", _("None"));
  hinting_.append("hintslight", _("Slight"));
  hinting_.append("hintmedium", _("Medium"));
  hinting_.append("hintfull", _("Full"));
  rgba_.append("none", _("None"));
  rgba_.append("rgb", "RGB");
  rgba_.append("bgr", "BGR");
  rgba_.append("vrgb", _("Vertical RGB"));
  rgba_.append("vbgr", _("Vertical BGR"));
  dpi_.set_range(50, 500);
  dpi_.set_increments(1, 10);
  dpi_.set_digits(0);
  FormGrid render_form;
  render_form.add(_("Antialiasing"), antialias_);
  render_form.add(_("Hinting"), hinting_);
  render_form.add(_("Subpixel order"), rgba_);
  custom_dpi_.set_label(_("Custom DPI"));
  render_form.add_control(custom_dpi_);
  render_form.add("DPI", dpi_);
  rendering->pack_start(render_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Font rendering"), *rendering), Gtk::PACK_SHRINK);

  auto* interface = make_vbox(8);
  toolbar_.append("icons", _("Icons only"));
  toolbar_.append("text", _("Text only"));
  toolbar_.append("both", _("Text under icons"));
  toolbar_.append("both-horiz", _("Text beside icons"));
  window_scale_.append("1", "1×");
  window_scale_.append("2", "2×");
  menu_images_.set_label(_("Show images in menus"));
  button_images_.set_label(_("Show images in buttons"));
  edit_accels_.set_label(_("Let menus be edited with the keyboard"));
  header_buttons_.set_label(_("Put buttons in dialog headers"));
  FormGrid ui_form;
  ui_form.add(_("Toolbar style"), toolbar_);
  ui_form.add(_("Window scaling"), window_scale_);
  ui_form.add_control(menu_images_);
  ui_form.add_control(button_images_);
  ui_form.add_control(edit_accels_);
  ui_form.add_control(header_buttons_);
  interface->pack_start(ui_form.grid(), Gtk::PACK_SHRINK);
  auto* note = make_label(
      _("Window scaling is the GTK integer factor. Per-display RandR scale is on the Display page."));
  note->set_line_wrap(true);
  interface->pack_start(*note, Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Interface"), *interface), Gtk::PACK_SHRINK);

  gtk_theme_.signal_changed().connect([this] {
    if (freeze_ > 0 || gtk_theme_.get_active_id().empty()) {
      return;
    }
    store_.set_string("xsettings", "/Net/ThemeName", gtk_theme_.get_active_id());
    sync_xfwm_if_needed();
    pair_clearlooks_border();
    schedule_cards();
  });
  icon_theme_.signal_changed().connect([this] {
    if (freeze_ > 0 || icon_theme_.get_active_id().empty()) {
      return;
    }
    store_.set_string("xsettings", "/Net/IconThemeName", icon_theme_.get_active_id());
    schedule_cards();
  });
  xfwm_theme_.signal_changed().connect([this] {
    if (freeze_ > 0 || xfwm_theme_.get_active_id().empty()) {
      return;
    }
    store_.set_string("xfwm4", "/general/theme", xfwm_theme_.get_active_id());
  });
  sync_themes_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool("xsettings", "/Xfce/SyncThemes", sync_themes_.get_active());
    sync_xfwm_if_needed();
  });
  font_.signal_font_set().connect([this] {
    if (freeze_ == 0) {
      store_.set_string("xsettings", "/Gtk/FontName", font_.get_font_name());
      schedule_cards();
    }
  });
  mono_.signal_font_set().connect([this] {
    if (freeze_ == 0) {
      store_.set_string("xsettings", "/Gtk/MonospaceFontName", mono_.get_font_name());
    }
  });
  title_font_.signal_font_set().connect([this] {
    if (freeze_ == 0) {
      store_.set_string("xfwm4", "/general/title_font", title_font_.get_font_name());
    }
  });
  title_align_.signal_changed().connect([this] {
    if (freeze_ > 0 || title_align_.get_active_id().empty()) {
      return;
    }
    store_.set_string("xfwm4", "/general/title_alignment", title_align_.get_active_id());
  });
  antialias_.signal_changed().connect([this] {
    if (freeze_ > 0 || antialias_.get_active_id().empty()) {
      return;
    }
    store_.set_int("xsettings", "/Xft/Antialias", std::stoi(antialias_.get_active_id()));
  });
  hinting_.signal_changed().connect([this] {
    if (freeze_ > 0 || hinting_.get_active_id().empty()) {
      return;
    }
    const std::string hint_style = hinting_.get_active_id();
    store_.set_string("xsettings", "/Xft/HintStyle", hint_style);
    store_.set_int("xsettings", "/Xft/Hinting", hint_style == "hintnone" ? 0 : 1);
  });
  rgba_.signal_changed().connect([this] {
    if (freeze_ > 0 || rgba_.get_active_id().empty()) {
      return;
    }
    store_.set_string("xsettings", "/Xft/RGBA", rgba_.get_active_id());
  });
  custom_dpi_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    dpi_.set_sensitive(custom_dpi_.get_active());
    if (custom_dpi_.get_active()) {
      int dpi = store_.get_int("xsettings", "/Xfce/LastCustomDPI", -1);
      if (dpi < 50) {
        dpi = xft_dpi_to_spin(store_.get_int("xsettings", "/Xft/DPI", -1));
      }
      if (dpi < 50) {
        dpi = 96;
      }
      dpi_.set_value(dpi);
      store_.set_int("xsettings", "/Xft/DPI", spin_to_xft_dpi(dpi));
      store_.set_int("xsettings", "/Xfce/LastCustomDPI", dpi);
    } else {
      store_.set_int("xsettings", "/Xfce/LastCustomDPI", dpi_.get_value_as_int());
      store_.set_int("xsettings", "/Xft/DPI", -1);
    }
  });
  dpi_.signal_value_changed().connect([this] {
    if (freeze_ > 0 || !custom_dpi_.get_active()) {
      return;
    }
    const int value = dpi_.get_value_as_int();
    store_.set_int("xsettings", "/Xft/DPI", spin_to_xft_dpi(value));
    store_.set_int("xsettings", "/Xfce/LastCustomDPI", value);
  });
  toolbar_.signal_changed().connect([this] {
    if (freeze_ > 0 || toolbar_.get_active_id().empty()) {
      return;
    }
    store_.set_string("xsettings", "/Gtk/ToolbarStyle", toolbar_.get_active_id());
  });
  menu_images_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("xsettings", "/Gtk/MenuImages", menu_images_.get_active());
    }
  });
  button_images_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("xsettings", "/Gtk/ButtonImages", button_images_.get_active());
    }
  });
  edit_accels_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("xsettings", "/Gtk/CanChangeAccels", edit_accels_.get_active());
    }
  });
  header_buttons_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("xsettings", "/Gtk/DialogsUseHeader", header_buttons_.get_active());
    }
  });
  window_scale_.signal_changed().connect([this] {
    if (freeze_ > 0 || window_scale_.get_active_id().empty()) {
      return;
    }
    store_.set_int("xsettings", "/Gdk/WindowScalingFactor",
                   std::stoi(window_scale_.get_active_id()));
  });

  load();
  show_all();
}

void AppearancePage::fill_themes(Gtk::ComboBoxText& combo,
                                 const std::vector<ThemeEntry>& themes,
                                 const std::string& current) {
  // load() runs on every visit to the page (on_page_shown) and on revert,
  // so start from an empty list; otherwise each reload appends the themes
  // again and the list fills with repeats (TEM-93).
  combo.remove_all();
  bool saw = false;
  for (const auto& theme : themes) {
    combo.append(theme.id, theme.name == theme.id ? theme.id : theme.name + "  (" + theme.id + ")");
    if (theme.id == current) {
      saw = true;
    }
  }
  if (!current.empty() && saw) {
    combo.set_active_id(current);
  } else if (current.empty() && !themes.empty()) {
    combo.set_active(0);
  }
}

void AppearancePage::remember_light_themes() {
  LightThemes saved = load_light_themes(dark_style_memory_path());
  if (!light_theme_.empty() && !name_is_dark(light_theme_)) {
    saved.gtk = light_theme_;
  }
  if (!light_xfwm_.empty() && light_xfwm_ != "LCOS Clearlooks Dark") {
    saved.xfwm = light_xfwm_;
  }
  save_light_themes(dark_style_memory_path(), saved);
}

void AppearancePage::pair_clearlooks_border() {
  const std::string gtk = gtk_theme_.get_active_id();
  const std::string xfwm = xfwm_theme_.get_active_id();
  const bool dark = gtk == "LCOS Clearlooks Dark";
  if (dark) {
    if (!xfwm.empty() && xfwm != "LCOS Clearlooks Dark") {
      light_xfwm_ = xfwm;
      remember_light_themes();
    }
    if (xfwm == "LCOS Clearlooks Dark") {
      return;
    }
    xfwm_theme_.set_active_id("LCOS Clearlooks Dark");
    if (xfwm_theme_.get_active_id() == "LCOS Clearlooks Dark") {
      // A launch that finds the GTK theme already dark pairs the border
      // without counting that pairing as a change the user made.
      if (freeze_ > 0) {
        store_.set_string_untracked("xfwm4", "/general/theme", "LCOS Clearlooks Dark");
      } else {
        store_.set_string("xfwm4", "/general/theme", "LCOS Clearlooks Dark");
      }
    }
    return;
  }
  if (xfwm != "LCOS Clearlooks Dark") {
    if (!xfwm.empty()) {
      light_xfwm_ = xfwm;
    }
    return;
  }
  if (light_xfwm_.empty()) {
    light_xfwm_ = load_light_themes(dark_style_memory_path()).xfwm;
  }
  const std::string back = restore_light_xfwm_theme(light_xfwm_);
  xfwm_theme_.set_active_id(back);
  if (xfwm_theme_.get_active_id() != back) {
    xfwm_theme_.set_active(0);
  }
  if (!xfwm_theme_.get_active_id().empty() && xfwm_theme_.get_active_id() != "LCOS Clearlooks Dark") {
    const std::string theme = xfwm_theme_.get_active_id();
    if (freeze_ > 0) {
      store_.set_string_untracked("xfwm4", "/general/theme", theme);
    } else {
      store_.set_string("xfwm4", "/general/theme", theme);
    }
  }
}

void AppearancePage::sync_xfwm_if_needed() {
  if (!sync_themes_.get_active() || gtk_theme_.get_active_id().empty()) {
    return;
  }
  const std::string theme = gtk_theme_.get_active_id();
  const auto xfwm = scan_xfwm_themes(data_roots("themes", true));
  for (const auto& entry : xfwm) {
    if (entry.id == theme) {
      Freeze freeze(freeze_);
      xfwm_theme_.set_active_id(theme);
      store_.set_string("xfwm4", "/general/theme", theme);
      return;
    }
  }
}

void AppearancePage::load() {
  Freeze freeze(freeze_);
  const std::string gtk = store_.get_string("xsettings", "/Net/ThemeName", "Adwaita");
  const std::string icons = store_.get_string("xsettings", "/Net/IconThemeName", "Adwaita");
  const std::string xfwm = store_.get_string("xfwm4", "/general/theme", "Default");
  gtk_themes_ = scan_gtk_themes(data_roots("themes", true));
  icon_themes_ = scan_icon_themes(data_roots("icons", true));
  fill_themes(gtk_theme_, gtk_themes_, gtk);
  fill_themes(icon_theme_, icon_themes_, icons);
  fill_themes(xfwm_theme_, scan_xfwm_themes(data_roots("themes", true)), xfwm);
  sync_themes_.set_active(store_.get_bool("xsettings", "/Xfce/SyncThemes", false));
  font_.set_font_name(store_.get_string("xsettings", "/Gtk/FontName", "Sans 10"));
  mono_.set_font_name(store_.get_string("xsettings", "/Gtk/MonospaceFontName", "Monospace 10"));
  title_font_.set_font_name(store_.get_string("xfwm4", "/general/title_font", "Sans Bold 9"));
  title_align_.set_active_id(store_.get_string("xfwm4", "/general/title_alignment", "center"));
  antialias_.set_active_id(std::to_string(store_.get_int("xsettings", "/Xft/Antialias", -1)));
  const std::string hint = store_.get_string("xsettings", "/Xft/HintStyle", "hintslight");
  hinting_.set_active_id(hint.empty() ? "hintslight" : hint);
  const std::string sub = store_.get_string("xsettings", "/Xft/RGBA", "none");
  rgba_.set_active_id(sub.empty() ? "none" : sub);
  const int stored_dpi = store_.get_int("xsettings", "/Xft/DPI", -1);
  const int dpi = xft_dpi_to_spin(stored_dpi);
  custom_dpi_.set_active(dpi > 0);
  dpi_.set_sensitive(dpi > 0);
  const int shown = dpi > 0 ? dpi : store_.get_int("xsettings", "/Xfce/LastCustomDPI", 96);
  dpi_.set_value(shown > 0 ? shown : 96);
  const std::string toolbar = store_.get_string("xsettings", "/Gtk/ToolbarStyle", "both-horiz");
  toolbar_.set_active_id(toolbar.empty() ? "both-horiz" : toolbar);
  menu_images_.set_active(store_.get_bool("xsettings", "/Gtk/MenuImages", true));
  button_images_.set_active(store_.get_bool("xsettings", "/Gtk/ButtonImages", true));
  edit_accels_.set_active(store_.get_bool("xsettings", "/Gtk/CanChangeAccels", false));
  header_buttons_.set_active(store_.get_bool("xsettings", "/Gtk/DialogsUseHeader", false));
  const int scale = store_.get_int("xsettings", "/Gdk/WindowScalingFactor", 1);
  window_scale_.set_active_id(scale >= 2 ? "2" : "1");
  shown_font_size_ = parse_font_spec(font_.get_font_name()).size;
  const LightThemes saved = load_light_themes(dark_style_memory_path());
  if (gtk != "LCOS Clearlooks Dark" && !xfwm.empty() && xfwm != "LCOS Clearlooks Dark") {
    light_xfwm_ = xfwm;
  } else if (gtk == "LCOS Clearlooks Dark") {
    // Started while Dark style is already on: the light themes from before
    // are only known from the saved file.
    light_xfwm_ = saved.xfwm;
    light_theme_ = saved.gtk;
  }
  pair_clearlooks_border();
  rebuild_cards();
}

AppearancePage::~AppearancePage() {
  if (cards_idle_.connected()) {
    cards_idle_.disconnect();
  }
  delete fonts_dialog_;
  fonts_dialog_ = nullptr;
}

bool AppearancePage::dark_style_available() const {
  for (const auto& theme : gtk_themes_) {
    if (name_is_dark(theme.id) || name_is_dark(theme.name)) {
      return true;
    }
  }
  return false;
}

bool AppearancePage::dark_style_on() const {
  return name_is_dark(gtk_theme_.get_active_id());
}

void AppearancePage::set_dark_style(bool on, bool keep) {
  if (on == dark_style_on()) {
    return;
  }
  // The Overview switch writes the GTK theme and the matching xfwm4 border
  // together. Both stay in the visit snapshot. Commiting only ThemeName
  // left Cancel restoring the border and keeping the GTK theme.
  const std::string previous_page = store_.edit_page();
  // Overview's quick settings apply right away, so the theme and border
  // this writes are kept at once instead of waiting in "1 unsaved change"
  // (TEST-PASS L5, carried over from cc-110-9 L4). Keys the Appearance
  // page itself had already changed in this visit stay pending with it.
  store_.set_edit_page(keep ? kQuickPage : "appearance");
  if (on) {
    const std::string current = gtk_theme_.get_active_id();
    if (!name_is_dark(current)) {
      light_theme_ = current;
      remember_light_themes();
    }
    std::string chosen;
    for (const auto& theme : gtk_themes_) {
      if (theme.id == "LCOS Clearlooks Dark") {
        chosen = theme.id;
        break;
      }
    }
    const std::string folded = current;
    for (const auto& theme : gtk_themes_) {
      if (!chosen.empty()) {
        break;
      }
      if (!name_is_dark(theme.id) && !name_is_dark(theme.name)) {
        continue;
      }
      if (!folded.empty() && (theme.id.find(folded) != std::string::npos ||
                              folded.find(theme.id) != std::string::npos)) {
        chosen = theme.id;
        break;
      }
      if (chosen.empty()) {
        chosen = theme.id;
      }
    }
    if (!chosen.empty()) {
      gtk_theme_.set_active_id(chosen);
    }
  } else {
    if (light_theme_.empty()) {
      light_theme_ = load_light_themes(dark_style_memory_path()).gtk;
    }
    std::string back = restore_light_gtk_theme(light_theme_);
    bool have_back = false;
    for (const auto& theme : gtk_themes_) {
      if (theme.id == back) {
        have_back = true;
      }
    }
    if (!have_back) {
      back.clear();
      for (const auto& theme : gtk_themes_) {
        if (theme.id == "Clearlooks-Phenix") {
          back = theme.id;
          break;
        }
      }
      if (back.empty()) {
        for (const auto& theme : gtk_themes_) {
          if (!name_is_dark(theme.id) && !name_is_dark(theme.name)) {
            back = theme.id;
            break;
          }
        }
      }
    }
    if (!back.empty()) {
      gtk_theme_.set_active_id(back);
    }
  }
  store_.set_edit_page(previous_page);
  if (keep) {
    store_.drop_page(kQuickPage);
  }
}

void AppearancePage::schedule_cards() {
  if (cards_idle_.connected()) {
    return;
  }
  cards_idle_ = Glib::signal_idle().connect([this] {
    cards_idle_.disconnect();
    rebuild_cards();
    return false;
  });
}

void AppearancePage::set_default_family(const std::string& family) {
  font_.set_font_name(format_font_spec(family, shown_font_size_));
}

void AppearancePage::set_default_size(int size) {
  shown_font_size_ = size;
  const FontSpec spec = parse_font_spec(font_.get_font_name());
  const std::string family = spec.family.empty() ? "Sans" : spec.family;
  font_.set_font_name(format_font_spec(family, size));
}

void AppearancePage::show_font_dialog() {
  if (fonts_dialog_ == nullptr) {
    auto* parent = dynamic_cast<Gtk::Window*>(get_toplevel());
    fonts_dialog_ = parent != nullptr ? new Gtk::Dialog("Fonts", *parent, true)
                                      : new Gtk::Dialog("Fonts", true);
    auto* grid_host = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    grid_host->set_margin_top(12);
    grid_host->set_margin_bottom(12);
    grid_host->set_margin_start(12);
    grid_host->set_margin_end(12);
    FormGrid form;
    form.add(_("Default font"), font_);
    form.add(_("Monospace font"), mono_);
    form.add(_("Title bar font"), title_font_);
    form.add(_("Title alignment"), title_align_);
    grid_host->pack_start(form.grid(), Gtk::PACK_SHRINK);
    fonts_dialog_->get_content_area()->pack_start(*grid_host, Gtk::PACK_SHRINK);
    fonts_dialog_->add_button(_("Close"), Gtk::RESPONSE_CLOSE);
    fonts_dialog_->signal_response().connect([this](int) {
      if (fonts_dialog_ != nullptr) {
        fonts_dialog_->hide();
      }
    });
  }
  fonts_dialog_->show_all();
  fonts_dialog_->present();
}

void AppearancePage::rebuild_cards() {
  const std::string gtk = gtk_theme_.get_active_id();
  const std::string icons = icon_theme_.get_active_id();
  clear_flow(style_cards_);
  for (const auto& theme : gtk_themes_) {
    const bool selected = theme.id == gtk;
    auto* swatch = Gtk::manage(new StyleSwatch(name_is_dark(theme.id) || name_is_dark(theme.name),
                                               name_is_contrast(theme.id) || name_is_contrast(theme.name)));
    Glib::ustring meta;
    if (theme.id == "Clearlooks-Phenix") {
      meta = "Default";
    }
    auto* card = make_card(*swatch, theme.name, meta, selected);
    card->set_tooltip_text(theme.id == theme.name ? Glib::ustring(theme.name)
                                                   : Glib::ustring(theme.name + " (" + theme.id + ")"));
    const std::string id = theme.id;
    card->signal_clicked().connect([this, id] {
      if (gtk_theme_.get_active_id() != id) {
        gtk_theme_.set_active_id(id);
      }
    });
    style_cards_.insert(*card, -1);
  }
  clear_flow(icon_cards_);
  for (const auto& theme : icon_themes_) {
    const bool selected = theme.id == icons;
    auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    row->set_margin_top(8);
    row->set_margin_bottom(8);
    row->set_margin_start(8);
    row->set_margin_end(8);
    row->set_halign(Gtk::ALIGN_CENTER);
    auto legacy = custom_icon_theme(theme.id);
    const char* names[] = {"folder", "text-x-generic", "computer", "image-x-generic",
                           "audio-x-generic"};
    for (const char* name : names) {
      auto* image = Gtk::manage(new Gtk::Image());
      image->set_pixel_size(32);
      try {
        auto pixbuf = legacy->load_icon(name, 32, 1, Gtk::ICON_LOOKUP_FORCE_SIZE);
        if (pixbuf) {
          image->set(pixbuf);
        }
      } catch (const Glib::Error&) {
      }
      row->pack_start(*image, Gtk::PACK_SHRINK);
    }
    auto* card = make_card(*row, theme.name, "", selected);
    card->set_tooltip_text(theme.id == theme.name ? Glib::ustring(theme.name)
                                                   : Glib::ustring(theme.name + " (" + theme.id + ")"));
    const std::string id = theme.id;
    card->signal_clicked().connect([this, id] {
      if (icon_theme_.get_active_id() != id) {
        icon_theme_.set_active_id(id);
      }
    });
    icon_cards_.insert(*card, -1);
  }

  const FontSpec current = parse_font_spec(font_.get_font_name());
  const std::string family = current.family;
  shown_font_size_ = current.size;
  std::vector<std::string> families;
  auto add_family = [&](const std::string& name) {
    if (name.empty()) {
      return;
    }
    if (std::find(families.begin(), families.end(), name) == families.end()) {
      families.push_back(name);
    }
  };
  auto map = Glib::wrap(pango_cairo_font_map_get_default(), true);
  std::vector<std::string> installed;
  if (map) {
    for (const auto& face : map->list_families()) {
      if (face) {
        installed.push_back(face->get_name());
      }
    }
  }
  auto exists = [&](const std::string& name) {
    return std::find(installed.begin(), installed.end(), name) != installed.end();
  };
  const char* preferred[] = {"DejaVu Sans", "Noto Sans", "Fira Sans", "Liberation Sans",
                             "Cantarell", "Ubuntu", "DejaVu Serif", "FreeSans"};
  if (exists(family) || family.empty()) {
    add_family(family.empty() ? "Sans" : family);
  } else {
    add_family(family);
  }
  for (const char* name : preferred) {
    if (exists(name)) {
      add_family(name);
    }
    if (families.size() >= 4) {
      break;
    }
  }
  for (const auto& name : installed) {
    if (families.size() >= 4) {
      break;
    }
    add_family(name);
  }
  clear_flow(font_cards_);
  for (const auto& name : families) {
    const bool selected = name == family;
    auto* preview = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    preview->set_margin_top(8);
    preview->set_margin_bottom(6);
    preview->set_margin_start(10);
    preview->set_margin_end(10);
    preview->set_size_request(-1, 72);
    auto* sample = Gtk::manage(new Gtk::Label("Aa"));
    sample->set_halign(Gtk::ALIGN_START);
    sample->override_font(Pango::FontDescription(name + " 28"));
    auto* line = Gtk::manage(new Gtk::Label("The quick brown fox"));
    line->set_halign(Gtk::ALIGN_START);
    line->set_ellipsize(Pango::ELLIPSIZE_END);
    line->override_font(Pango::FontDescription(name + " 11"));
    line->get_style_context()->add_class("lcos-dim");
    preview->pack_start(*sample, Gtk::PACK_SHRINK);
    preview->pack_start(*line, Gtk::PACK_SHRINK);
    auto* card = make_card(*preview, name, "", selected);
    card->signal_clicked().connect([this, name] { set_default_family(name); });
    font_cards_.insert(*card, -1);
  }
  for (int i = 0; i < 4; ++i) {
    const int sizes[] = {9, 10, 11, 12};
    if (font_size_buttons_[i] == nullptr) {
      continue;
    }
    if (std::fabs(static_cast<double>(sizes[i]) - shown_font_size_) < 0.05) {
      font_size_buttons_[i]->get_style_context()->add_class("lcos-on");
    } else {
      font_size_buttons_[i]->get_style_context()->remove_class("lcos-on");
    }
  }
  show_all();
}

}  // namespace lcos
