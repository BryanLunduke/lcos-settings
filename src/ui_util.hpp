// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_UI_UTIL_HPP
#define LCOS_UI_UTIL_HPP

#include <gtkmm/cellrenderertext.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/colorbutton.h>
#include <gtkmm/combobox.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/container.h>
#include <gtkmm/dialog.h>
#include <gtkmm/messagedialog.h>
#include <glibmm/main.h>
#include <glibmm/spawn.h>
#include <gtkmm/entry.h>
#include <gtkmm/frame.h>
#include <gtkmm/grid.h>
#include <gtkmm/label.h>
#include <gtkmm/levelbar.h>
#include <gtkmm/listbox.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/menu.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/menuitem.h>
#include <gtkmm/checkmenuitem.h>
#include <gtkmm/scale.h>
#include <gtkmm/togglebutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/separator.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/stack.h>
#include <gtkmm/treeview.h>
#include <gtkmm/widget.h>
#include <gtkmm/window.h>

#include <algorithm>
#include <unistd.h>

#include <functional>
#include <map>
#include <utility>
#include <set>
#include <string>
#include <vector>

#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>

#include <gtk/gtk.h>

#include "logic/scroll_guard.hpp"
#include "i18n.hpp"
#include "logic/advanced_tools.hpp"
#include "logic/ui_copy.hpp"
#include "logic/ui_copy.hpp"

namespace lcos {

// One caption column for every page, so the controls start at the same x.
// A longer caption wraps inside this width instead of widening the column.
constexpr int kFormLabelWidth = 200;
constexpr int kDialogMargin = 12;
constexpr int kDialogSpacing = 8;
// Shared page rhythm: the gap between cards, between the page rule and the
// first card or section bar, and between a section bar and its first card.
constexpr int kCardSpacing = 12;
// Narrowest combo, so an empty or one-word combo matches the others.
constexpr int kComboMinWidth = 160;
// Nested options (a checkbox that depends on the one above) step in by this.
constexpr int kNestedIndent = 24;

// A form caption. Its width is the caption column, never more: a long
// caption wraps, so it cannot push every control on the page to the right
// (the shared size group used to grow with the widest caption seen so far).
class CaptionLabel : public Gtk::Label {
 public:
  explicit CaptionLabel(const Glib::ustring& text) : Gtk::Label(text) {}

 protected:
  void get_preferred_width_vfunc(int& minimum_width, int& natural_width) const override {
    Gtk::Label::get_preferred_width_vfunc(minimum_width, natural_width);
    minimum_width = std::min(minimum_width, kFormLabelWidth);
    natural_width = std::min(std::max(natural_width, minimum_width), kFormLabelWidth);
  }
};

inline Gtk::Label* make_label(const Glib::ustring& text) {
  auto* label = Gtk::manage(new Gtk::Label(text));
  label->set_halign(Gtk::ALIGN_START);
  label->set_valign(Gtk::ALIGN_CENTER);
  label->set_xalign(0);
  return label;
}

// Letters already used by the window footer (Apply, Cancel, OK, Revert, Keep).
// begin_mnemonic_page() resets the rest so each page can reuse letters.
inline std::set<gunichar>& page_mnemonic_letters() {
  static std::set<gunichar> letters;
  return letters;
}

inline void begin_mnemonic_page() {
  auto& used = page_mnemonic_letters();
  used.clear();
  const gunichar reserved[] = {'a', 'c', 'k', 'o', 'p', 'r'};
  for (gunichar letter : reserved) {
    used.insert(letter);
  }
}

// Underline the first unused letter. Captions that already contain '_' are left alone.
inline Glib::ustring mnemonic_label(const Glib::ustring& caption) {
  if (caption.empty() || caption.find('_') != Glib::ustring::npos) {
    return caption;
  }
  auto& used = page_mnemonic_letters();
  gunichar chosen = 0;
  for (auto it = caption.begin(); it != caption.end(); ++it) {
    const gunichar ch = *it;
    if (!g_unichar_isalnum(ch)) {
      continue;
    }
    const gunichar lower = g_unichar_tolower(ch);
    if (used.count(lower) == 0) {
      chosen = lower;
      break;
    }
  }
  if (chosen == 0) {
    return caption;
  }
  used.insert(chosen);
  Glib::ustring marked;
  bool placed = false;
  for (auto it = caption.begin(); it != caption.end(); ++it) {
    if (!placed && g_unichar_tolower(*it) == chosen) {
      marked.push_back('_');
      placed = true;
    }
    marked.push_back(*it);
  }
  return marked;
}

inline void tip_when_ellipsized(Gtk::Label& label) {
  // is_ellipsized() is often false during size-allocate, before the layout
  // updates, which used to clear a tooltip that had just been set. Keep the
  // full string whenever the line does not fit, and never wipe a tooltip that
  // already shows that string.
  label.signal_size_allocate().connect([&label](Gtk::Allocation& allocation) {
    const Glib::ustring text = label.get_text();
    if (text.empty()) {
      return;
    }
    int minimum = 0;
    int natural = 0;
    label.get_preferred_width(minimum, natural);
    bool clipped = natural > allocation.get_width() + 1;
    if (auto layout = label.get_layout()) {
      clipped = clipped || layout->is_ellipsized();
    }
    if (clipped || label.get_line_wrap()) {
      label.set_tooltip_text(text);
    }
  });
}

inline Glib::ustring strip_mnemonic_marks(const Glib::ustring& in) {
  Glib::ustring out;
  for (auto it = in.begin(); it != in.end(); ++it) {
    if (*it != '_') {
      out.push_back(*it);
      continue;
    }
    auto next = it;
    ++next;
    if (next != in.end() && *next == '_') {
      out.push_back('_');
      ++it;
    }
  }
  return out;
}

inline gunichar mnemonic_letter(const Glib::ustring& in) {
  for (auto it = in.begin(); it != in.end(); ++it) {
    if (*it != '_') {
      continue;
    }
    auto next = it;
    ++next;
    if (next == in.end()) {
      break;
    }
    if (*next == '_') {
      ++it;
      continue;
    }
    return g_unichar_tolower(*next);
  }
  return 0;
}

inline Glib::ustring with_mnemonic(const Glib::ustring& plain, gunichar letter) {
  Glib::ustring out;
  bool placed = false;
  for (auto it = plain.begin(); it != plain.end(); ++it) {
    if (!placed && g_unichar_isalnum(*it) && g_unichar_tolower(*it) == letter) {
      out.push_back('_');
      placed = true;
    }
    out.push_back(*it);
  }
  return placed ? out : plain;
}

inline gunichar pick_mnemonic_letter(const Glib::ustring& plain, const std::set<gunichar>& used) {
  for (auto it = plain.begin(); it != plain.end(); ++it) {
    if (!g_unichar_isalnum(*it)) {
      continue;
    }
    const gunichar lower = g_unichar_tolower(*it);
    if (used.count(lower) == 0) {
      return lower;
    }
  }
  return 0;
}

inline void set_accessible_name(Gtk::Widget& widget, const Glib::ustring& name) {
  const Glib::ustring plain = strip_mnemonic_marks(name);
  if (plain.empty()) {
    return;
  }
  if (auto accessible = widget.get_accessible()) {
    accessible->set_name(plain);
  }
}

// Footer and infobar letters are reserved on every page: Apply, Cancel, OK,
// Revert, and the infobar Apply (A_pply) and Keep is not used. P is A_pply.
inline void uniquify_mnemonics(Gtk::Widget& root) {
  std::set<gunichar> used = {'a', 'c', 'k', 'o', 'p', 'r'};
  // set_label() replaces a button's child, so collect the controls first and
  // never keep a pointer to a label that lives inside a button.
  std::vector<Gtk::Button*> buttons;
  std::vector<Gtk::Label*> labels;
  std::function<void(Gtk::Widget&)> walk = [&](Gtk::Widget& widget) {
    if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
      buttons.push_back(button);
    } else if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
      bool inside_button = false;
      for (auto* parent = label->get_parent(); parent != nullptr; parent = parent->get_parent()) {
        if (dynamic_cast<Gtk::Button*>(parent) != nullptr) {
          inside_button = true;
          break;
        }
      }
      if (!inside_button && label->get_use_underline()) {
        labels.push_back(label);
      }
    }
    if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
      container->foreach ([&](Gtk::Widget& child) { walk(child); });
    }
  };
  walk(root);
  auto claim = [&](const Glib::ustring& marked) -> Glib::ustring {
    const Glib::ustring plain = strip_mnemonic_marks(marked);
    const gunichar current = mnemonic_letter(marked);
    if (current != 0 && used.count(current) == 0) {
      used.insert(current);
      return marked;
    }
    const gunichar letter = pick_mnemonic_letter(plain, used);
    if (letter == 0) {
      return plain;
    }
    used.insert(letter);
    return with_mnemonic(plain, letter);
  };
  for (auto* label : labels) {
    const Glib::ustring next = claim(label->get_label());
    label->set_use_underline(next.find('_') != Glib::ustring::npos);
    if (next != label->get_label()) {
      label->set_label(next);
    }
  }
  for (auto* button : buttons) {
    if (button->get_label().empty()) {
      continue;
    }
    if (!button->get_use_underline() && button->get_label().find('_') == Glib::ustring::npos) {
      continue;
    }
    const Glib::ustring next = claim(button->get_label());
    button->set_use_underline(next.find('_') != Glib::ustring::npos);
    if (next != button->get_label()) {
      button->set_label(next);
    }
    if (auto accessible = button->get_accessible()) {
      accessible->set_name(strip_mnemonic_marks(next));
    }
  }
}

// The caption is the accessible name. A slider packed in a box, and a mute
// toggle that only has an icon, still need the name on the control itself.
inline bool names_from_caption(Gtk::Widget& child) {
  return GTK_IS_SCALE(child.gobj()) || GTK_IS_TOGGLE_BUTTON(child.gobj()) ||
         GTK_IS_LEVEL_BAR(child.gobj()) || GTK_IS_SWITCH(child.gobj()) ||
         GTK_IS_ENTRY(child.gobj()) || GTK_IS_LIST_BOX(child.gobj()) ||
         GTK_IS_TREE_VIEW(child.gobj()) || GTK_IS_CALENDAR(child.gobj());
}

inline void name_control(Gtk::Widget& widget, const Glib::ustring& name) {
  set_accessible_name(widget, name);
  if (!names_from_caption(widget)) {
    // The caption sits on a row that holds the real control.
  }
  std::function<void(Gtk::Widget&, int)> visit = [&](Gtk::Widget& child, int depth) {
    if (names_from_caption(child)) {
      set_accessible_name(child, name);
    }
    if (depth >= 2) {
      return;
    }
    if (auto* container = dynamic_cast<Gtk::Container*>(&child)) {
      container->foreach ([&](Gtk::Widget& nested) { visit(nested, depth + 1); });
    }
  };
  visit(widget, 0);
}

// Help text indented with the group body. It wraps inside the page instead
// of asking the window to grow, and stays dimmer than the controls.
inline Gtk::Label* make_note(const Glib::ustring& text) {
  auto* label = make_label(text);
  label->set_line_wrap(true);
  label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  label->set_width_chars(24);
  label->set_max_width_chars(56);
  label->set_hexpand(true);
  label->set_halign(Gtk::ALIGN_FILL);
  label->set_margin_start(12);
  label->set_margin_end(12);
  label->get_style_context()->add_class("lcos-faint");
  label->get_style_context()->add_class("lcos-note");
  return label;
}

inline void legacy_icon_candidates(const std::string& name, std::vector<std::string>& out);

// One GtkIconTheme per custom theme name for the whole process. Each
// Gtk::IconTheme::create() reads every index.theme on the search path again,
// and the sidebar alone asked for three of them per icon on every page
// switch (about 150 ms each time). A shared theme still notices installed
// or removed icons: GTK rescans its folders when they change.
inline Glib::RefPtr<Gtk::IconTheme> custom_icon_theme(const std::string& name) {
  static auto* themes = new std::map<std::string, Glib::RefPtr<Gtk::IconTheme>>();
  auto found = themes->find(name);
  if (found != themes->end()) {
    return found->second;
  }
  auto theme = Gtk::IconTheme::create();
  theme->set_custom_theme(name);
  (*themes)[name] = theme;
  return theme;
}

// Results of load_legacy_pixbuf by name and size. Cleared when any of the
// themes it reads changes, so a new icon theme or a newly installed icon is
// picked up exactly as before. Callers copy a pixbuf before editing it.
inline std::map<std::pair<std::string, int>, Glib::RefPtr<Gdk::Pixbuf>>& legacy_pixbuf_cache() {
  static auto* cache = new std::map<std::pair<std::string, int>, Glib::RefPtr<Gdk::Pixbuf>>();
  return *cache;
}

// found says whether the icon itself (or one of its legacy names) was
// found, rather than the generic fallback or nothing.
inline Glib::RefPtr<Gdk::Pixbuf> load_legacy_pixbuf_uncached(const std::string& name, int size,
                                                             bool* found = nullptr) {
  if (found != nullptr) {
    *found = true;
  }
  std::vector<std::string> names;
  legacy_icon_candidates(name, names);
  auto legacy = custom_icon_theme("AdwaitaLegacy");
  auto fallback = Gtk::IconTheme::get_default();
  Glib::RefPtr<Gtk::IconTheme> elementary = custom_icon_theme("elementary-xfce");
  Glib::RefPtr<Gtk::IconTheme> hicolor = custom_icon_theme("hicolor");
  // Exact name in Adwaita Legacy first. elementary-xfce supplies glyphs that
  // set does not ship, such as bluetooth and the XFCE panel.
  const Glib::RefPtr<Gtk::IconTheme> themes[] = {legacy, elementary, hicolor, fallback};
  for (const auto& candidate : names) {
    for (const auto& theme : themes) {
      if (!theme) {
        continue;
      }
      try {
        auto pixbuf = theme->load_icon(candidate, size, 1, Gtk::ICON_LOOKUP_FORCE_SIZE);
        if (pixbuf) {
          return pixbuf;
        }
      } catch (const Glib::Error&) {
      }
      try {
        auto pixbuf = theme->load_icon(candidate, size, 1, Gtk::IconLookupFlags(0));
        if (pixbuf) {
          return pixbuf;
        }
      } catch (const Glib::Error&) {
      }
    }
  }
  if (found != nullptr) {
    *found = false;
  }
  if (legacy) {
    try {
      return legacy->load_icon("applications-system", size, 1, Gtk::ICON_LOOKUP_FORCE_SIZE);
    } catch (const Glib::Error&) {
    }
  }
  return {};
}

// Has GTK look at the shared custom themes' folders again (cheap: it only
// compares folder times). A screen-less custom theme otherwise only does
// that during a lookup, and cached icons are never looked up again. Clears
// the icon cache when something changed.
inline void rescan_custom_icon_themes() {
  for (const char* theme : {"AdwaitaLegacy", "elementary-xfce", "hicolor"}) {
    custom_icon_theme(theme)->rescan_if_needed();
  }
}

inline Glib::RefPtr<Gdk::Pixbuf> load_legacy_pixbuf(const std::string& name, int size) {
  static bool watching = false;
  if (!watching) {
    watching = true;
    auto forget = [] { legacy_pixbuf_cache().clear(); };
    for (const char* theme : {"AdwaitaLegacy", "elementary-xfce", "hicolor"}) {
      custom_icon_theme(theme)->signal_changed().connect(forget);
    }
    if (auto fallback = Gtk::IconTheme::get_default()) {
      fallback->signal_changed().connect(forget);
    }
  }
  auto& cache = legacy_pixbuf_cache();
  const auto key = std::make_pair(name, size);
  auto found = cache.find(key);
  if (found != cache.end()) {
    return found->second;
  }
  bool exact = false;
  auto pixbuf = load_legacy_pixbuf_uncached(name, size, &exact);
  // Misses are not kept: an icon installed while Command Center is open
  // (Lunduke Terminal's, say) shows on the next redraw instead of staying
  // on the fallback until restart (review L3).
  if (exact) {
    cache[key] = pixbuf;
  }
  return pixbuf;
}

// One icon and one line, used when a service is missing or a list is empty.
inline Gtk::Box* make_empty_state(const char* icon_name, const Glib::ustring& text,
                                 Gtk::Label** label_out = nullptr) {
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  box->set_halign(Gtk::ALIGN_CENTER);
  box->set_valign(Gtk::ALIGN_CENTER);
  box->set_hexpand(true);
  box->set_margin_top(22);
  box->set_margin_bottom(18);
  box->get_style_context()->add_class("lcos-empty");
  auto* image = Gtk::manage(new Gtk::Image());
  image->set_pixel_size(32);
  if (auto pixbuf = load_legacy_pixbuf(icon_name, 32)) {
    image->set(pixbuf);
  }
  auto* label = make_label(text);
  label->set_line_wrap(true);
  label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  label->set_max_width_chars(48);
  label->set_hexpand(true);
  label->set_valign(Gtk::ALIGN_CENTER);
  label->get_style_context()->add_class("lcos-note");
  if (label_out != nullptr) {
    *label_out = label;
  }
  box->pack_start(*image, Gtk::PACK_SHRINK);
  box->pack_start(*label, Gtk::PACK_EXPAND_WIDGET);
  return box;
}

// Names to try, in order, inside Adwaita Legacy before any other theme.
// Adwaita Legacy 46 has no bluetooth glyph and no preferences-desktop-apps.
inline void legacy_icon_candidates(const std::string& name, std::vector<std::string>& out) {
  out.clear();
  out.push_back(name);
  if (name == "org.xfce.panel" || name == "preferences-desktop-apps" || name == "panel") {
    out.emplace_back("preferences-desktop");
  } else if (name == "org.lunduke.LundukeTerminal") {
    out.emplace_back("utilities-terminal");
  } else if (name == "input-mouse") {
    out.emplace_back("preferences-desktop-peripherals");
  } else if (name == "preferences-other") {
    out.emplace_back("applications-other");
  } else if (name == "battery") {
    out.emplace_back("battery-full-charged");
  } else if (name == "software-update-available") {
    out.emplace_back("system-software-update");
  } else if (name == "printer") {
    out.emplace_back("printer-printing");
  } else if (name == "network-wired") {
    out.emplace_back("preferences-system-network");
  }
}

inline void prepare_dialog_box(Gtk::Box& box) {
  box.set_margin_top(kDialogMargin);
  box.set_margin_bottom(kDialogMargin);
  box.set_margin_start(kDialogMargin);
  box.set_margin_end(kDialogMargin);
  box.set_spacing(kDialogSpacing);
}

inline void prepare_dialog(Gtk::Dialog& dialog) {
  prepare_dialog_box(*dialog.get_content_area());
  dialog.set_default_response(Gtk::RESPONSE_OK);
}

inline void configure_scale(Gtk::Scale& scale) {
  // One value width for form sliders, so "20", "500", and "1200" all end
  // their troughs at the same x.
  scale.get_style_context()->add_class("lcos-form-scale");
  scale.set_value_pos(Gtk::POS_RIGHT);
  scale.set_hexpand(true);
  scale.set_halign(Gtk::ALIGN_FILL);
}

// Size a combo to its text, capped so a long item cannot stretch the control
// to the window edge. The popup matches the button.
inline void cap_combo_width(Gtk::ComboBox& combo) {
  combo.set_can_focus(true);
  // An empty combo (no input device yet) is as wide as a short one instead
  // of shrinking to its arrow.
  int request_w = 0;
  int request_h = 0;
  combo.get_size_request(request_w, request_h);
  if (request_w < kComboMinWidth) {
    combo.set_size_request(kComboMinWidth, request_h);
  }
  combo.set_hexpand(false);
  combo.set_halign(Gtk::ALIGN_START);
  combo.set_valign(Gtk::ALIGN_CENTER);
  gtk_combo_box_set_popup_fixed_width(combo.gobj(), TRUE);
  for (auto* cell : combo.get_cells()) {
    if (auto* text = dynamic_cast<Gtk::CellRendererText*>(cell)) {
      text->property_ellipsize() = Pango::ELLIPSIZE_END;
      // Wide enough for a normal label ("Automatic (DHCP)", "Built-in Audio").
      // Fixed choices up to 34 characters ("Monitor with the mouse pointer",
      // "Same as the system language") show in full when there is room
      // (TEST-PASS L42, L44); the minimum width is unchanged.
      text->property_width_chars() = 22;
      text->property_max_width_chars() = 34;
    }
  }
  // The button shows at most 34 characters. The tooltip is the full item.
  combo.signal_changed().connect([&combo] {
    Glib::ustring full;
    if (auto* labeled = dynamic_cast<Gtk::ComboBoxText*>(&combo)) {
      full = labeled->get_active_text();
    }
    if (full.length() > 34) {
      combo.set_tooltip_text(full);
    }
  });
}

inline void fit_tree_view(Gtk::TreeView& view) {
  view.set_hexpand(true);
  view.set_vexpand(true);
  for (auto* column : view.get_columns()) {
    if (column == nullptr) {
      continue;
    }
    bool has_text = false;
    for (auto* cell : column->get_cells()) {
      if (auto* text = dynamic_cast<Gtk::CellRendererText*>(cell)) {
        text->property_ellipsize() = Pango::ELLIPSIZE_END;
        has_text = true;
      }
    }
    column->set_sizing(Gtk::TREE_VIEW_COLUMN_FIXED);
    if (!has_text) {
      // A checkbox or icon column stays narrow, so the text columns get
      // the room instead of a wide empty column with a centred tick.
      column->set_resizable(false);
      column->set_expand(false);
      column->set_min_width(28);
      // A width the page already chose (the 28 px icon column) is kept;
      // otherwise the header word ("On") and a checkbox fit in 44 px.
      const int chosen = column->get_fixed_width();
      column->set_fixed_width(chosen > 0 ? std::min(chosen, 48) : 44);
      continue;
    }
    column->set_resizable(true);
    column->set_expand(true);
    column->set_min_width(48);
    column->set_fixed_width(120);
  }
}

inline Gtk::Box* make_vbox(int spacing = 8) {
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, spacing));
  return box;
}

// A page body that can shrink with the window. The scrollbar appears only
// when the contents do not fit. The minimum stays small so the window can
// be about half the default height.
inline void prepare_page_scroll(Gtk::ScrolledWindow& scroll) {
  // Horizontal automatic lets a wide page scroll instead of squeezing the
  // sidebar. Overlay drawing keeps the bar off pages that actually fit.
  scroll.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
  scroll.set_shadow_type(Gtk::SHADOW_NONE);
  // Keep the scrollbar beside the page instead of drawing it over the
  // right-hand controls. Overlay bars covered the Display page's Mirror
  // button whenever the page scrolled (BryanLunduke/LCOS#221). A bar that
  // is not overlaid only takes width while it is shown, so a page that fits
  // still stays clear.
  scroll.set_overlay_scrolling(false);
  scroll.set_propagate_natural_height(false);
  scroll.set_propagate_natural_width(false);
  scroll.set_min_content_height(0);
  scroll.set_min_content_width(0);
  scroll.get_style_context()->add_class("lcos-page");
}

// Segmented section control used in place of a stock notebook. The pages that
// were not redrawn as cards still have several groups; this keeps that
// organization and matches the linked buttons on Display and Appearance.
class SectionNotebook : public Gtk::Box {
 public:
  SectionNotebook() : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0) {
    bar_.get_style_context()->add_class("lcos-sections");
    bar_.set_halign(Gtk::ALIGN_START);
    bar_.set_margin_bottom(kCardSpacing);
    stack_.set_vexpand(true);
    stack_.set_hexpand(true);
    pack_start(bar_, Gtk::PACK_SHRINK);
    pack_start(stack_, Gtk::PACK_EXPAND_WIDGET);
  }

  void append_page(Gtk::Widget& child, const Glib::ustring& title) {
    auto* button = Gtk::manage(new Gtk::Button(title));
    button->set_relief(Gtk::RELIEF_NONE);
    button->set_focus_on_click(true);
    const int index = static_cast<int>(pages_.size());
    button->signal_clicked().connect([this, index] { set_current_page(index); });
    bar_.pack_start(*button, Gtk::PACK_SHRINK);
    stack_.add(child, "page-" + std::to_string(index));
    pages_.push_back(&child);
    buttons_.push_back(button);
    if (pages_.size() == 1) {
      set_current_page(0);
    }
  }

  int get_n_pages() const { return static_cast<int>(pages_.size()); }

  Glib::ustring page_title(int index) const {
    if (index < 0 || index >= get_n_pages()) {
      return {};
    }
    return buttons_[static_cast<std::size_t>(index)]->get_label();
  }

  int get_current_page() const { return current_; }

  void set_current_page(int index) {
    if (index < 0 || index >= get_n_pages()) {
      return;
    }
    current_ = index;
    stack_.set_visible_child(*pages_[static_cast<std::size_t>(index)]);
    for (int i = 0; i < get_n_pages(); ++i) {
      auto context = buttons_[static_cast<std::size_t>(i)]->get_style_context();
      if (i == index) {
        context->add_class("lcos-on");
      } else {
        context->remove_class("lcos-on");
      }
    }
  }

  // Case-insensitive match on the section title, so --page=power/system works.
  bool select_title(const Glib::ustring& name) {
    const Glib::ustring want = name.lowercase();
    if (want.empty()) {
      return false;
    }
    for (int i = 0; i < get_n_pages(); ++i) {
      if (buttons_[static_cast<std::size_t>(i)]->get_label().lowercase() == want) {
        set_current_page(i);
        return true;
      }
    }
    return false;
  }

 private:
  Gtk::Box bar_{Gtk::ORIENTATION_HORIZONTAL, 0};
  Gtk::Stack stack_;
  std::vector<Gtk::Widget*> pages_;
  std::vector<Gtk::Button*> buttons_;
  int current_ = 0;
};

// Opens the named section on the first segmented control under widget.
// `--page=window-manager/advanced` uses this.
inline bool select_notebook_section(Gtk::Widget& widget, const std::string& name) {
  if (name.empty()) {
    return false;
  }
  if (auto* book = dynamic_cast<SectionNotebook*>(&widget)) {
    return book->select_title(name);
  }
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    bool found = false;
    container->foreach ([&](Gtk::Widget& child) {
      if (!found) {
        found = select_notebook_section(child, name);
      }
    });
    return found;
  }
  return false;
}

// The first card title under widget that section_title_matches name.
inline Gtk::Label* find_group_title(Gtk::Widget& widget, const std::string& name) {
  if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
    if (label->get_style_context()->has_class("lcos-group-title") &&
        section_title_matches(label->get_text().raw(), name)) {
      return label;
    }
    return nullptr;
  }
  Gtk::Label* found = nullptr;
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    container->foreach ([&](Gtk::Widget& child) {
      if (found == nullptr) {
        found = find_group_title(child, name);
      }
    });
  }
  return found;
}

// Scrolls the page so the card holding title starts at the top.
inline bool scroll_to_group(Gtk::Label& title) {
  Gtk::Widget* card = title.get_parent() != nullptr ? title.get_parent()->get_parent() : nullptr;
  if (card == nullptr) {
    return false;
  }
  Gtk::ScrolledWindow* scroll = nullptr;
  for (auto* parent = card->get_parent(); parent != nullptr; parent = parent->get_parent()) {
    if ((scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent)) != nullptr) {
      break;
    }
  }
  if (scroll == nullptr || scroll->get_child() == nullptr) {
    return false;
  }
  int x = 0;
  int y = 0;
  if (!card->translate_coordinates(*scroll->get_child(), 0, 0, x, y)) {
    return false;
  }
  auto adjustment = scroll->get_vadjustment();
  const double top = std::max(0.0, static_cast<double>(y) - 4.0);
  adjustment->set_value(std::min(top, adjustment->get_upper() - adjustment->get_page_size()));
  return true;
}

// A segmented control first; otherwise the card whose title matches
// (TEST-PASS L8: --page=network/wifi scrolls to Wi-Fi).
inline bool select_section(Gtk::Widget& widget, const std::string& name) {
  if (select_notebook_section(widget, name)) {
    return true;
  }
  if (name.empty()) {
    return false;
  }
  auto* title = find_group_title(widget, name);
  if (title == nullptr) {
    return false;
  }
  scroll_to_group(*title);
  // The page may not have its final size yet on the first show. Track the
  // title so a close during those 200 ms cannot touch a destroyed label.
  Glib::signal_timeout().connect_once(
      sigc::track_obj([title] { scroll_to_group(*title); }, *title), 200);
  return true;
}

inline Gtk::ScrolledWindow* make_page_scroll(Gtk::Widget& child) {
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  scroll->add(child);
  return scroll;
}

// A wheel over an unfocused spin, combo, or slider used to change its value
// while the page scrolled. gtkmm connects signals after the default handler,
// which has already applied the wheel by then. Connect first and stop that
// handler so the scroll reaches the page. A focused control still changes.
inline bool widget_or_child_focused(Gtk::Widget& widget) {
  if (widget.has_focus() || widget.is_focus()) {
    return true;
  }
  Gtk::Widget* focus = nullptr;
  if (auto* window = dynamic_cast<Gtk::Window*>(widget.get_toplevel())) {
    focus = window->get_focus();
  }
  return focus != nullptr && (focus == &widget || focus->is_ancestor(widget));
}

inline void guard_scroll_unless_focused(Gtk::Widget& widget) {
  if (widget.get_data("lcos-scroll-guard") != nullptr) {
    return;
  }
  widget.set_data("lcos-scroll-guard", widget.gobj());
  widget.add_events(Gdk::SCROLL_MASK | Gdk::SMOOTH_SCROLL_MASK);
  // false: g_signal_connect, before GTK's RUN_LAST scroll handler.
  widget.signal_scroll_event().connect(
      [&widget](GdkEventScroll*) {
        if (scroll_event_should_block_change(widget_or_child_focused(widget))) {
          g_signal_stop_emission_by_name(widget.gobj(), "scroll-event");
        }
        return false;
      },
      false);
}

inline void guard_scroll_tree(Gtk::Widget& widget) {
  if (dynamic_cast<Gtk::SpinButton*>(&widget) != nullptr ||
      dynamic_cast<Gtk::ComboBox*>(&widget) != nullptr ||
      dynamic_cast<Gtk::Scale*>(&widget) != nullptr) {
    guard_scroll_unless_focused(widget);
  }
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    container->foreach ([&](Gtk::Widget& child) { guard_scroll_tree(child); });
  }
}

// A soft card with a heading, so every page uses the same group chrome.
inline Gtk::Box* make_frame(const Glib::ustring& title, Gtk::Widget& child) {
  auto* frame = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  frame->get_style_context()->add_class("lcos-group");
  // No margin of its own: normalize_card_spacing() gives every column of
  // cards the same kCardSpacing gap.
  frame->set_margin_top(0);
  auto* head = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  auto* label = Gtk::manage(new Gtk::Label(title));
  label->set_halign(Gtk::ALIGN_START);
  label->get_style_context()->add_class("lcos-group-title");
  // The card itself is the boundary (8 px corners and a hairline, like the
  // Overview card), so the title no longer needs a rule beside it.
  head->pack_start(*label, Gtk::PACK_SHRINK);
  child.set_margin_start(12);
  child.set_margin_end(6);
  child.set_margin_top(8);
  child.set_margin_bottom(4);
  frame->pack_start(*head, Gtk::PACK_SHRINK);
  frame->pack_start(child, Gtk::PACK_SHRINK);
  return frame;
}

// Every vertical box that holds cards uses the same gap between them, so the
// rhythm does not depend on which helper or page built the column.
inline void normalize_card_spacing(Gtk::Widget& widget) {
  if (auto* box = dynamic_cast<Gtk::Box*>(&widget)) {
    if (box->get_orientation() == Gtk::ORIENTATION_VERTICAL) {
      bool holds_card = false;
      box->foreach ([&](Gtk::Widget& child) {
        if (child.get_style_context()->has_class("lcos-group")) {
          holds_card = true;
        }
      });
      if (holds_card) {
        box->set_spacing(kCardSpacing);
      }
    }
  }
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    container->foreach ([](Gtk::Widget& child) { normalize_card_spacing(child); });
  }
}

// A small rounded status badge ("Connected", "Default", "Paused") in the
// theme's greys, its selected blue, or the existing amber.
inline Gtk::Label* make_pill(const Pill& pill) {
  auto* label = Gtk::manage(new Gtk::Label(pill.text));
  auto style = label->get_style_context();
  style->add_class("lcos-badge");
  switch (pill.tone) {
    case PillTone::On:
      style->add_class("lcos-badge-on");
      break;
    case PillTone::Busy:
      style->add_class("lcos-badge-busy");
      break;
    case PillTone::Paused:
      style->add_class("lcos-badge-paused");
      break;
    case PillTone::Neutral:
      break;
  }
  label->set_valign(Gtk::ALIGN_CENTER);
  return label;
}

// Changes an existing pill's text and tone in place.
inline void set_pill(Gtk::Label& label, const Pill& pill) {
  label.set_text(pill.text);
  auto style = label.get_style_context();
  style->remove_class("lcos-badge-on");
  style->remove_class("lcos-badge-busy");
  style->remove_class("lcos-badge-paused");
  if (pill.tone == PillTone::On) {
    style->add_class("lcos-badge-on");
  } else if (pill.tone == PillTone::Busy) {
    style->add_class("lcos-badge-busy");
  } else if (pill.tone == PillTone::Paused) {
    style->add_class("lcos-badge-paused");
  }
}

inline Gtk::Box* make_pills(const std::vector<Pill>& pills) {
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 4));
  box->set_valign(Gtk::ALIGN_CENTER);
  for (const auto& pill : pills) {
    box->pack_start(*make_pill(pill), Gtk::PACK_SHRINK);
  }
  return box;
}

// A button that belongs to one list row. No mnemonic (every row has one);
// the accessible name says which row it acts on.
inline Gtk::Button* make_row_button(const Glib::ustring& label, const Glib::ustring& accessible,
                                    bool primary = false) {
  auto* button = Gtk::manage(new Gtk::Button(label));
  button->set_use_underline(false);
  button->set_valign(Gtk::ALIGN_CENTER);
  button->get_style_context()->add_class("lcos-row-action");
  if (primary) {
    button->get_style_context()->add_class("lcos-primary");
  }
  button->set_focus_on_click(false);
  set_accessible_name(*button, accessible);
  return button;
}

// A quiet text link on a row ("Test page").
inline Gtk::Button* make_row_link(const Glib::ustring& label, const Glib::ustring& accessible) {
  auto* button = make_row_button(label, accessible);
  button->get_style_context()->remove_class("lcos-row-action");
  button->get_style_context()->add_class("lcos-link-button");
  button->set_relief(Gtk::RELIEF_NONE);
  return button;
}

struct RowMenuItem {
  Glib::ustring label;
  std::function<void()> run;
  // A check item when set; the bool is its current state.
  bool check = false;
  bool active = false;
};

// The "…" overflow button at the end of a row, for the rarer actions.
inline Gtk::MenuButton* make_row_menu(const Glib::ustring& accessible, const std::vector<RowMenuItem>& items) {
  auto* button = Gtk::manage(new Gtk::MenuButton());
  button->set_label("…");
  button->set_valign(Gtk::ALIGN_CENTER);
  button->get_style_context()->add_class("lcos-row-action");
  button->get_style_context()->add_class("lcos-row-more");
  button->set_focus_on_click(false);
  // Short, so it is not cut off at the window's right edge (TEST-PASS L33).
  button->set_tooltip_text("More actions");
  set_accessible_name(*button, accessible);
  auto* menu = Gtk::manage(new Gtk::Menu());
  for (const auto& item : items) {
    Gtk::MenuItem* entry = nullptr;
    if (item.check) {
      auto* check = Gtk::manage(new Gtk::CheckMenuItem(item.label));
      check->set_active(item.active);
      entry = check;
    } else {
      entry = Gtk::manage(new Gtk::MenuItem(item.label));
    }
    auto run = item.run;
    entry->signal_activate().connect([run] {
      if (run) {
        run();
      }
    });
    menu->append(*entry);
  }
  menu->show_all();
  button->set_popup(*menu);
  return button;
}

// Sizes a row list's scroller to its rows, up to max_height, then it
// scrolls. Page viewports hand children their minimum height, so natural
// height propagation alone would leave the list at its minimum.
inline void fit_list_height(Gtk::ListBox& list, int max_height) {
  Gtk::Widget* parent = list.get_parent();
  auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent);
  if (scroll == nullptr && parent != nullptr) {
    scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent->get_parent());
  }
  if (scroll == nullptr) {
    return;
  }
  int minimum = 0;
  int natural = 0;
  list.get_preferred_height(minimum, natural);
  scroll->set_min_content_height(std::max(36, std::min(natural, max_height)));
}

// A list row with an icon, a strong name, pills, an optional dim line, and
// the row's own actions on the right.
struct RowParts {
  Gtk::ListBoxRow* row = nullptr;
  Gtk::Box* actions = nullptr;
};

inline RowParts make_action_row(Gtk::Widget* icon, const Glib::ustring& name, const std::vector<Pill>& pills,
                                const Glib::ustring& detail) {
  RowParts parts;
  parts.row = Gtk::manage(new Gtk::ListBoxRow());
  parts.row->get_style_context()->add_class("lcos-action-row");
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  box->set_margin_top(6);
  box->set_margin_bottom(6);
  box->set_margin_start(10);
  box->set_margin_end(8);
  if (icon != nullptr) {
    icon->set_valign(Gtk::ALIGN_CENTER);
    box->pack_start(*icon, Gtk::PACK_SHRINK);
  }
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
  text->set_valign(Gtk::ALIGN_CENTER);
  auto* top = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  auto* title = make_label(name);
  title->get_style_context()->add_class("lcos-strong");
  title->set_ellipsize(Pango::ELLIPSIZE_END);
  top->pack_start(*title, Gtk::PACK_SHRINK);
  if (!pills.empty()) {
    top->pack_start(*make_pills(pills), Gtk::PACK_SHRINK);
  }
  text->pack_start(*top, Gtk::PACK_SHRINK);
  if (!detail.empty()) {
    auto* line = make_label(detail);
    line->get_style_context()->add_class("lcos-row-sub");
    line->set_ellipsize(Pango::ELLIPSIZE_END);
    text->pack_start(*line, Gtk::PACK_SHRINK);
  }
  box->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
  parts.actions = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  parts.actions->set_valign(Gtk::ALIGN_CENTER);
  box->pack_end(*parts.actions, Gtk::PACK_SHRINK);
  parts.row->add(*box);
  Glib::ustring spoken = name;
  for (const auto& pill : pills) {
    spoken += ", " + pill.text;
  }
  if (!detail.empty()) {
    spoken += ", " + detail;
  }
  if (auto accessible = parts.row->get_accessible()) {
    accessible->set_name(spoken);
  }
  return parts;
}

class FormGrid {
 public:
  // The width argument is ignored so every page shares one caption column.
  explicit FormGrid(int = kFormLabelWidth) : label_width_(kFormLabelWidth) {
    grid_ = Gtk::manage(new Gtk::Grid());
    grid_->set_row_spacing(8);
    grid_->set_column_spacing(12);
    grid_->set_margin_top(2);
  }

  Gtk::Grid& grid() { return *grid_; }

  // The wallpaper column is narrower than the shared caption column. Call
  // this before add() so the spacer and the captions use the same width.
  void set_label_width(int width) {
    if (width >= 64) {
      label_width_ = width;
    }
  }

  Gtk::Label* add(const Glib::ustring& caption, Gtk::Widget& widget) {
    const Glib::ustring marked = mnemonic_label(caption);
    auto* label = Gtk::manage(new CaptionLabel(marked));
    // Marks the caption for SettingsPage::align_labels().
    label->set_data("lcos-form-caption", label->gobj());
    label->set_halign(Gtk::ALIGN_START);
    label->set_valign(Gtk::ALIGN_CENTER);
    label->set_xalign(0);
    if (marked.find('_') != Glib::ustring::npos) {
      label->set_use_underline(true);
    }
    label->set_mnemonic_widget(widget);
    label->set_size_request(label_width_, -1);
    // Every caption wraps inside the shared column. An explicit line break
    // still keeps a parenthetical on its own line.
    label->set_line_wrap(true);
    label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    label->set_width_chars(22);
    label->set_max_width_chars(30);
    // Combos, scales, and text entries use the control column. A box is
    // filled so a scale or field packed inside it can still grow. Spins
    // and colour buttons stay at their natural width.
    // SpinButton is an Entry. Checking Entry first stretches the number and
    // the +/- buttons to opposite ends of the column.
    const bool spin = dynamic_cast<Gtk::SpinButton*>(&widget) != nullptr;
    const bool combo = dynamic_cast<Gtk::ComboBox*>(&widget) != nullptr;
    // Combos stay at their text width. Filling the column pushed the
    // arrangement list off the right edge of a 1100 px window.
    if (auto* entry = dynamic_cast<Gtk::Entry*>(&widget)) {
      if (!spin && entry->get_width_chars() < 18) {
        entry->set_width_chars(26);
      }
    }
    // Entries and spins stay at a text width. Scales use the rest of the
    // column so every page shares one control edge.
    const bool expand = !spin && !combo && dynamic_cast<Gtk::Entry*>(&widget) == nullptr &&
                        (dynamic_cast<Gtk::Scale*>(&widget) != nullptr ||
                         dynamic_cast<Gtk::Box*>(&widget) != nullptr);
    if (expand) {
      widget.set_hexpand(true);
      widget.set_halign(Gtk::ALIGN_FILL);
    } else {
      widget.set_hexpand(false);
      widget.set_halign(Gtk::ALIGN_START);
    }
    if (auto* combo_box = dynamic_cast<Gtk::ComboBox*>(&widget)) {
      cap_combo_width(*combo_box);
    }
    if (auto* scale = dynamic_cast<Gtk::Scale*>(&widget)) {
      configure_scale(*scale);
    }
    if (auto* spin_button = dynamic_cast<Gtk::SpinButton*>(&widget)) {
      if (spin_button->get_width_chars() < 6) {
        spin_button->set_width_chars(6);
      }
    }
    if (auto* color = dynamic_cast<Gtk::ColorButton*>(&widget)) {
      color->set_halign(Gtk::ALIGN_START);
    }
    if (auto* value = dynamic_cast<Gtk::Label*>(&widget)) {
      value->set_xalign(0);
      value->set_halign(Gtk::ALIGN_START);
    }
    name_control(widget, caption);
    guard_scroll_unless_focused(widget);
    grid_->attach(*label, 0, row_, 1, 1);
    grid_->attach(widget, 1, row_, 1, 1);
    ++row_;
    return label;
  }

  void add_full(Gtk::Widget& widget) {
    widget.set_hexpand(true);
    // A note inside a form starts at the caption edge, like the captions.
    if (widget.get_style_context()->has_class("lcos-note")) {
      widget.set_margin_start(0);
    }
    guard_scroll_unless_focused(widget);
    grid_->attach(widget, 0, row_, 2, 1);
    ++row_;
  }

  // Checkbox or button aligned with the control column, not the labels.
  // The spacer keeps the caption column at kFormLabelWidth even when this grid has
  // no captions, so a checkbox-only group lines up with the other pages.
  void add_control(Gtk::Widget& widget) {
    auto* spacer = Gtk::manage(new Gtk::Box());
    spacer->set_size_request(label_width_, 1);
    spacer->set_hexpand(false);
    spacer->set_valign(Gtk::ALIGN_START);
    grid_->attach(*spacer, 0, row_, 1, 1);
    widget.set_hexpand(true);
    widget.set_halign(Gtk::ALIGN_START);
    if (widget.get_style_context()->has_class("lcos-note")) {
      // A note about a checkbox-only group starts under the checkbox.
      widget.set_margin_start(0);
      widget.set_halign(Gtk::ALIGN_FILL);
    }
    if (auto* check = dynamic_cast<Gtk::CheckButton*>(&widget)) {
      // A long sentence must wrap inside the card. The natural width of an
      // unwrapped checkbox is what cuts the right border off a narrow page.
      if (auto* label = dynamic_cast<Gtk::Label*>(check->get_child())) {
        label->set_line_wrap(true);
        label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
        label->set_width_chars(20);
        // TEST-PASS L43: use the room there is before wrapping.
        label->set_max_width_chars(72);
        label->set_xalign(0);
        label->set_halign(Gtk::ALIGN_START);
      }
    }
    if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
      name_control(widget, button->get_label());
    } else {
      name_control(widget, {});
    }
    guard_scroll_unless_focused(widget);
    grid_->attach(widget, 1, row_, 1, 1);
    ++row_;
  }

 private:
  Gtk::Grid* grid_ = nullptr;
  int row_ = 0;
  int label_width_ = 164;
};

struct Freeze {
  int& depth;
  explicit Freeze(int& freeze_depth) : depth(freeze_depth) { ++depth; }
  ~Freeze() { --depth; }
};

inline void report_error(Gtk::Widget& owner, const Glib::ustring& title, const std::string& message) {
  auto* parent = dynamic_cast<Gtk::Window*>(owner.get_toplevel());
  Gtk::MessageDialog alert(title, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
  if (parent != nullptr && parent != dynamic_cast<Gtk::Window*>(&owner)) {
    alert.set_transient_for(*parent);
  }
  alert.set_secondary_text(message);
  alert.run();
}

inline void launch_program(Gtk::Widget& owner, const std::string& command) {
  try {
    Glib::spawn_command_line_async(command);
  } catch (const Glib::Error& error) {
    report_error(owner, "Could not open that settings program", error.what());
  }
}

// Starts the real program behind an Advanced button: the exact path from
// resolve_advanced_tool(), no PATH search, detached (own session, output to
// /dev/null, reaped by GLib). Returns an empty string on success, otherwise
// plain text for the page's error dialog.
inline std::string start_advanced_tool(AdvancedTool tool) {
  const AdvancedLaunch launch = advanced_launch_for(tool);
  if (!launch.available()) {
    return advanced_tool_tooltip(tool, false);
  }
  try {
    Glib::spawn_async(std::string(), std::vector<std::string>{launch.path},
                      Glib::SPAWN_STDOUT_TO_DEV_NULL | Glib::SPAWN_STDERR_TO_DEV_NULL,
                      Glib::SlotSpawnChildSetup([] { ::setsid(); }));
  } catch (const Glib::Error& error) {
    return std::string(_("The program could not be started: ")) + error.what();
  }
  return std::string();
}

// A button that opens one of the real tools. It is insensitive, with a plain
// tooltip, when the tool is not installed (or only its Command Center
// wrapper is); that is checked again whenever the page is shown and on click.
inline Gtk::Button* make_advanced_button(const Glib::ustring& label, AdvancedTool tool,
                                         std::function<void(const std::string&)> fail) {
  auto* button = Gtk::manage(new Gtk::Button(label));
  auto refresh = [button, tool] {
    const bool available = advanced_launch_for(tool).available();
    button->set_sensitive(available);
    button->set_tooltip_text(advanced_tool_tooltip(tool, available));
  };
  refresh();
  button->signal_map().connect(refresh);
  button->signal_clicked().connect([tool, fail, refresh] {
    const std::string error = start_advanced_tool(tool);
    refresh();
    if (!error.empty()) {
      fail(error);
    }
  });
  return button;
}

inline bool confirm_action(Gtk::Widget& owner, const Glib::ustring& title, const Glib::ustring& message,
                           const Glib::ustring& action) {
  auto* parent = dynamic_cast<Gtk::Window*>(owner.get_toplevel());
  Gtk::MessageDialog dialog(title, false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
  if (parent != nullptr && parent != dynamic_cast<Gtk::Window*>(&owner)) {
    dialog.set_transient_for(*parent);
  }
  dialog.set_secondary_text(message);
  dialog.add_button("_Cancel", Gtk::RESPONSE_CANCEL);
  dialog.add_button(action, Gtk::RESPONSE_OK);
  dialog.set_default_response(Gtk::RESPONSE_CANCEL);
  return dialog.run() == Gtk::RESPONSE_OK;
}

}  // namespace lcos

#endif
