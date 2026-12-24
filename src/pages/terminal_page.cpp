// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/terminal_page.hpp"

#include "i18n.hpp"
#include "ui_util.hpp"

#include <gdkmm/general.h>
#include <gdkmm/pixbuf.h>
#include <giomm/file.h>
#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <glibmm/markup.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/fixed.h>
#include <gtkmm/grid.h>
#include <gtkmm/overlay.h>
#include <gtkmm/separator.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace lcos {

namespace {

Glib::RefPtr<Gdk::Pixbuf> load_pixbuf(const std::string& path) {
  if (path.empty() || !g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)) {
    return {};
  }
  try {
    return Gdk::Pixbuf::create_from_file(path);
  } catch (const Glib::Error&) {
    return {};
  }
}

}  // namespace

// A picture shown at its own size, pixel for pixel. Every picture ships twice:
// NAME.png (or .jpg) at the size it is shown and NAME@2x.png, a second capture of the
// Terminal at twice the size. The widget picks one by the window's scale
// factor and puts it on the screen at whole pixels, so nothing is ever
// resized, filtered or blended. The pictures are screenshots of Lunduke
// Terminal itself; nothing is drawn on or over them.
class PreviewPicture : public Gtk::DrawingArea {
 public:
  PreviewPicture(int width, int height) : width_(width), height_(height) {
    set_size_request(width, height);
    property_scale_factor().signal_changed().connect([this] { queue_draw(); });
  }

  // BASE has no extension: BASE.png and BASE@2x.png are looked up. An empty
  // BASE shows the placeholder text instead.
  void set_picture(const std::string& base, const Glib::ustring& placeholder = Glib::ustring()) {
    if (base != base_) {
      base_ = base;
      for (int i = 0; i < 2; ++i) {
        pictures_[i] = Cairo::RefPtr<Cairo::Surface>();
        loaded_[i] = false;
      }
    }
    placeholder_ = placeholder;
    queue_draw();
  }

 protected:
  bool on_draw(const Cairo::RefPtr<Cairo::Context>& cr) override {
    const double w = get_allocated_width();
    const double h = get_allocated_height();
    int scale = std::max(1, get_scale_factor());
    Cairo::RefPtr<Cairo::Surface> surface;
    int logical_w = width_;
    int logical_h = height_;
    if (!base_.empty()) {
      surface = surface_for(scale >= 2 ? 1 : 0, logical_w, logical_h);
      if (!surface) {
        surface = surface_for(scale >= 2 ? 0 : 1, logical_w, logical_h);
      }
    }
    if (surface) {
      const double x = std::floor((w - logical_w) / 2.0);
      const double y = std::floor((h - logical_h) / 2.0);
      cr->set_source(surface, x, y);
      auto pattern = cr->get_source();
      // A picture is only ever drawn at its own scale; if it is not, repeat the
      // nearest pixel instead of smearing it.
      cairo_pattern_set_filter(pattern->cobj(), CAIRO_FILTER_NEAREST);
      cr->paint();
      return true;
    }
    cr->set_source_rgb(0.10, 0.10, 0.11);
    cr->paint();
    if (!placeholder_.empty()) {
      auto layout = create_pango_layout(placeholder_);
      layout->set_width(static_cast<int>((w - 16) * PANGO_SCALE));
      layout->set_alignment(Pango::ALIGN_CENTER);
      layout->set_wrap(Pango::WRAP_WORD_CHAR);
      int tw = 0;
      int th = 0;
      layout->get_pixel_size(tw, th);
      cr->set_source_rgb(0.78, 0.78, 0.76);
      cr->move_to(8, std::max(4.0, (h - th) / 2.0));
      layout->show_in_cairo_context(cr);
    }
    return true;
  }

 private:
  // index 0 = NAME.png (scale 1), 1 = NAME@2x.png (scale 2)
  Cairo::RefPtr<Cairo::Surface> surface_for(int index, int& logical_w, int& logical_h) {
    if (!loaded_[index]) {
      loaded_[index] = true;
      const std::string stem = base_ + (index == 1 ? "@2x" : "");
      auto pixbuf = load_pixbuf(stem + ".png");
      if (!pixbuf) {
        pixbuf = load_pixbuf(stem + ".jpg");
      }
      if (pixbuf) {
        pictures_[index] = Gdk::Cairo::create_surface_from_pixbuf(pixbuf, index == 1 ? 2 : 1);
        sizes_[index][0] = pixbuf->get_width() / (index == 1 ? 2 : 1);
        sizes_[index][1] = pixbuf->get_height() / (index == 1 ? 2 : 1);
      }
    }
    if (pictures_[index]) {
      logical_w = sizes_[index][0];
      logical_h = sizes_[index][1];
    }
    return pictures_[index];
  }

  int width_;
  int height_;
  std::string base_;
  Glib::ustring placeholder_;
  Cairo::RefPtr<Cairo::Surface> pictures_[2];
  bool loaded_[2] = {false, false};
  int sizes_[2][2] = {{0, 0}, {0, 0}};
};

namespace {

std::string find_preview_dir() {
  if (const char* env = g_getenv("LCOS_TERMINAL_PREVIEWS")) {
    return env;
  }
  // A launch from the source tree uses the captures next to the code.
  if (g_file_test("data/terminal-previews/row-amber.png", G_FILE_TEST_EXISTS) ||
      g_file_test("data/terminal-previews/row-amber.jpg", G_FILE_TEST_EXISTS)) {
    return "data/terminal-previews";
  }
  if (const char* root = g_getenv("LCOS_SOURCE_ROOT")) {
    const std::string dir = std::string(root) + "/data/terminal-previews";
    if (g_file_test((dir + "/row-amber.png").c_str(), G_FILE_TEST_EXISTS) ||
        g_file_test((dir + "/row-amber.jpg").c_str(), G_FILE_TEST_EXISTS)) {
      return dir;
    }
  }
  return LCOS_TERMINAL_PREVIEW_DIR;
}

PreviewPicture* thumbnail(const std::string& base, int width, int height) {
  auto* picture = Gtk::manage(new PreviewPicture(width, height));
  picture->set_picture(base);
  picture->set_halign(Gtk::ALIGN_CENTER);
  picture->set_valign(Gtk::ALIGN_CENTER);
  return picture;
}

Gtk::Label* small_label(const Glib::ustring& text, const char* css = "lcos-faint") {
  auto* label = make_label(text);
  label->get_style_context()->add_class(css);
  label->get_style_context()->add_class("lcos-term-small");
  return label;
}

Gtk::Widget* check_badge() {
  auto* badge = Gtk::manage(new Gtk::Label("✓"));
  badge->get_style_context()->add_class("lcos-check");
  badge->set_halign(Gtk::ALIGN_END);
  badge->set_valign(Gtk::ALIGN_START);
  badge->set_margin_top(2);
  badge->set_margin_end(2);
  badge->set_no_show_all(true);
  return badge;
}

void set_selected(Gtk::Button& button, Gtk::Widget* check, bool selected) {
  auto style = button.get_style_context();
  if (selected) {
    style->add_class("lcos-tcard-selected");
  } else {
    style->remove_class("lcos-tcard-selected");
  }
  if (check != nullptr) {
    check->set_visible(selected);
  }
}

std::set<std::string> installed_families(Gtk::Widget& widget) {
  std::set<std::string> names;
  auto context = widget.get_pango_context();
  if (!context) {
    return names;
  }
  for (const auto& family : context->list_families()) {
    names.insert(family->get_name());
  }
  return names;
}

Glib::ustring font_markup(const std::string& family, const Glib::ustring& text, const char* size) {
  return "<span font_family=\"" + Glib::Markup::escape_text(family) + "\" size=\"" + size + "\">" +
         Glib::Markup::escape_text(text) + "</span>";
}

const char* kSettingsHint =
    "Turns the glow, scan lines, screen curve, flicker, noise and color fringes up or down together. "
    "100 % is the look as designed.";

}  // namespace

TerminalPage::TerminalPage() : path_(terminal_settings_path()), preview_dir_(find_preview_dir()) {
  begin_mnemonic_page();
  captions_ = Gtk::SizeGroup::create(Gtk::SIZE_GROUP_HORIZONTAL);

  open_button_.set_label(_("Open a Terminal"));
  open_button_.set_use_underline(false);
  open_button_.set_valign(Gtk::ALIGN_CENTER);
  open_button_.set_hexpand(false);
  open_button_.set_halign(Gtk::ALIGN_END);
  // Keep the full label at scale 2; the header must not shrink this button.
  open_button_.set_size_request(148, -1);
  open_button_.get_style_context()->add_class("lcos-row-action");
  open_button_.set_tooltip_text(_("Start a new Lunduke Terminal window with these settings."));
  open_button_.signal_clicked().connect([this] {
    flush_pending_save();
    if (Glib::find_program_in_path(terminal_program_).empty()) {
      update_open_button();
      return;
    }
    launch_program(*this, terminal_program_);
  });

  scroll_ = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll_);
  scroll_->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  auto* page = make_vbox(kCardSpacing);
  scroll_->add(*page);
  pack_start(*scroll_, Gtk::PACK_EXPAND_WIDGET);

  error_note_ = make_note("");
  error_note_->get_style_context()->remove_class("lcos-faint");
  error_note_->get_style_context()->add_class("lcos-term-error");
  error_note_->set_margin_start(0);
  error_note_->set_no_show_all(true);
  page->pack_start(*error_note_, Gtk::PACK_SHRINK);

  page->pack_start(*build_monitor_card(), Gtk::PACK_SHRINK);
  page->pack_start(*build_screen_card(), Gtk::PACK_SHRINK);
  page->pack_start(*build_text_card(), Gtk::PACK_SHRINK);
  page->pack_start(*build_behavior_card(), Gtk::PACK_SHRINK);
  page->pack_start(*build_advanced(), Gtk::PACK_SHRINK);

  load();
  update_open_button();
}

TerminalPage::~TerminalPage() {
  if (save_timer_.connected()) {
    save_timer_.disconnect();
    save_now();
  }
  if (monitor_) {
    monitor_->cancel();
  }
}

void TerminalPage::on_page_shown() {
  load();
  update_open_button();
}

void TerminalPage::on_unmap() {
  flush_pending_save();
  SettingsPage::on_unmap();
}

void TerminalPage::flush_pending_save() {
  if (save_timer_.connected()) {
    save_now();
  }
}

void TerminalPage::set_terminal_program(const std::string& program) {
  terminal_program_ = program;
  update_open_button();
}

void TerminalPage::update_open_button() {
  const bool installed = !Glib::find_program_in_path(terminal_program_).empty();
  open_button_.set_sensitive(installed);
  open_button_.set_tooltip_text(installed ? _("Start a new Lunduke Terminal window with these settings.")
                                          : _("Lunduke Terminal is not installed. These settings are kept for "
                                              "when it is."));
}

void TerminalPage::set_settings_path(const std::string& path) {
  flush_pending_save();
  path_ = path;
  monitor_.reset();
  load();
}

std::string TerminalPage::preview_file(const std::string& kind, const std::string& look, int level) const {
  // A level that looks the same as the one below it is not shipped; it uses that one.
  for (int l = level; l >= 0; l -= 50) {
    const std::string base = preview_dir_ + "/" + kind + "-" + look + "-" + std::to_string(l);
    if (g_file_test((base + ".png").c_str(), G_FILE_TEST_IS_REGULAR) ||
        g_file_test((base + ".jpg").c_str(), G_FILE_TEST_IS_REGULAR)) {
      return base;
    }
  }
  return preview_dir_ + "/" + kind + "-" + look + "-" + std::to_string(level);
}

TerminalPage::Choice TerminalPage::make_choice(const Glib::ustring& name,
                                               const std::vector<std::pair<std::string, Glib::ustring>>& items,
                                               std::function<void(const std::string&)> picked) {
  Choice choice;
  choice.box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 0));
  choice.box->get_style_context()->add_class("lcos-linked");
  choice.box->set_halign(Gtk::ALIGN_START);
  set_accessible_name(*choice.box, name);
  for (const auto& item : items) {
    auto* button = Gtk::manage(new Gtk::Button(item.second));
    button->set_use_underline(false);
    button->set_focus_on_click(false);
    set_accessible_name(*button, name + ": " + item.second);
    const std::string id = item.first;
    button->signal_clicked().connect([this, id, picked] {
      if (freeze_ == 0) {
        picked(id);
      }
    });
    choice.box->pack_start(*button, Gtk::PACK_SHRINK);
    choice.ids.push_back(item.first);
    choice.buttons.push_back(button);
  }
  return choice;
}

void TerminalPage::set_choice(Choice& choice, const std::string& id) {
  for (std::size_t i = 0; i < choice.ids.size(); ++i) {
    auto style = choice.buttons[i]->get_style_context();
    if (choice.ids[i] == id) {
      style->add_class("lcos-on");
    } else {
      style->remove_class("lcos-on");
    }
  }
}

void TerminalPage::add_row(Gtk::Grid& grid, int& row, const Glib::ustring& caption, const Glib::ustring& help,
                           Gtk::Widget& control, Gtk::Label* note) {
  if (row > 0) {
    auto* rule = Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL));
    rule->get_style_context()->add_class("lcos-term-rule");
    grid.attach(*rule, 0, row++, 2, 1);
  }
  auto* left = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
  left->set_valign(Gtk::ALIGN_START);
  auto* title = make_label(caption);
  title->get_style_context()->add_class("lcos-strong");
  title->set_line_wrap(true);
  title->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  title->set_width_chars(12);
  title->set_max_width_chars(26);
  title->set_mnemonic_widget(control);
  left->pack_start(*title, Gtk::PACK_SHRINK);
  if (!help.empty()) {
    auto* sub = small_label(help);
    sub->set_line_wrap(true);
    sub->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    sub->set_width_chars(12);
    sub->set_max_width_chars(28);
    left->pack_start(*sub, Gtk::PACK_SHRINK);
  }
  captions_->add_widget(*left);
  auto* right = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
  right->set_hexpand(true);
  right->set_valign(Gtk::ALIGN_CENTER);
  right->pack_start(control, Gtk::PACK_SHRINK);
  if (note != nullptr) {
    note->set_line_wrap(true);
    note->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    note->set_width_chars(20);
    note->set_max_width_chars(64);
    note->set_xalign(0);
    right->pack_start(*note, Gtk::PACK_SHRINK);
  }
  name_control(control, caption);
  guard_scroll_unless_focused(control);
  grid.attach(*left, 0, row, 1, 1);
  grid.attach(*right, 1, row, 1, 1);
  ++row;
}

Gtk::Widget* TerminalPage::build_monitor_card() {
  auto* body = make_vbox(12);

  // The preview and the list of monitors sit side by side when the page is
  // wide enough, and stack when it is not (a 960 px wide window at scale 2
  // or a small screen). The pictures keep their exact size either way, so
  // only the layout changes and nothing is ever scaled.
  auto* top = Gtk::manage(new Gtk::FlowBox());
  top->set_selection_mode(Gtk::SELECTION_NONE);
  top->set_homogeneous(false);
  top->set_min_children_per_line(1);
  top->set_max_children_per_line(2);
  top->set_column_spacing(14);
  top->set_row_spacing(12);
  set_accessible_name(*top, "Monitor preview and list");

  auto* left = make_vbox(6);
  preview_ = Gtk::manage(new PreviewPicture(336, 252));
  // The Terminal's window frame and menu bar are drawn here with GTK around
  // the capture; the capture itself shows only the Terminal's screen.
  auto* window = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  window->get_style_context()->add_class("lcos-term-window");
  window->set_halign(Gtk::ALIGN_CENTER);
  auto* titlebar = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 0));
  titlebar->get_style_context()->add_class("lcos-term-titlebar");
  auto* title_text = Gtk::manage(new Gtk::Label("Terminal"));
  title_text->get_style_context()->add_class("lcos-term-title");
  titlebar->pack_start(*title_text, Gtk::PACK_EXPAND_WIDGET);
  for (int i = 0; i < 3; ++i) {
    auto* button = Gtk::manage(new Gtk::Box());
    button->get_style_context()->add_class("lcos-term-wbtn");
    titlebar->pack_end(*button, Gtk::PACK_SHRINK);
  }
  auto* menubar = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 0));
  menubar->get_style_context()->add_class("lcos-term-menubar");
  for (const char* item : {"File", "Edit", "View", "Terminal", "Help"}) {
    auto* menu = Gtk::manage(new Gtk::Label(item));
    menu->get_style_context()->add_class("lcos-term-menu");
    menubar->pack_start(*menu, Gtk::PACK_SHRINK);
  }
  window->pack_start(*titlebar, Gtk::PACK_SHRINK);
  window->pack_start(*menubar, Gtk::PACK_SHRINK);
  window->pack_start(*preview_, Gtk::PACK_SHRINK);
  left->pack_start(*window, Gtk::PACK_SHRINK);
  preview_caption_ = small_label("", "lcos-dim");
  preview_caption_->set_line_wrap(true);
  preview_caption_->set_max_width_chars(46);
  preview_caption_->set_halign(Gtk::ALIGN_CENTER);
  preview_caption_->set_justify(Gtk::JUSTIFY_CENTER);
  left->pack_start(*preview_caption_, Gtk::PACK_SHRINK);
  left->set_halign(Gtk::ALIGN_CENTER);
  left->set_valign(Gtk::ALIGN_START);
  top->add(*left);

  auto* list = make_vbox(6);
  list->set_size_request(304, -1);
  list->set_hexpand(true);
  auto* monitors = make_vbox(6);
  set_accessible_name(*monitors, "Monitors");
  for (const auto& look : terminal_looks()) {
    if (!look.monitor) {
      continue;
    }
    LookCard card;
    card.id = look.id;
    card.button = Gtk::manage(new Gtk::Button());
    card.button->set_relief(Gtk::RELIEF_NONE);
    card.button->get_style_context()->add_class("lcos-tcard");
    card.button->get_style_context()->add_class("lcos-term-row");
    card.button->set_focus_on_click(false);
    set_accessible_name(*card.button, look.label);
    auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
    row->pack_start(*thumbnail(preview_dir_ + "/row-" + look.id, 72, 54), Gtk::PACK_SHRINK);
    auto* words = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
    words->set_valign(Gtk::ALIGN_CENTER);
    auto* name = make_label(look.name);
    name->get_style_context()->add_class("lcos-strong");
    words->pack_start(*name, Gtk::PACK_SHRINK);
    words->pack_start(*small_label(look.detail), Gtk::PACK_SHRINK);
    row->pack_start(*words, Gtk::PACK_EXPAND_WIDGET);
    card.pill = make_pill(Pill{std::to_string(look.cols) + " × " + std::to_string(look.rows), PillTone::Neutral});
    // Room for the check badge in the corner of the chosen row.
    card.pill->set_margin_end(14);
    row->pack_end(*card.pill, Gtk::PACK_SHRINK);
    auto* overlay = Gtk::manage(new Gtk::Overlay());
    overlay->add(*row);
    card.check = check_badge();
    overlay->add_overlay(*card.check);
    card.button->add(*overlay);
    const std::string id = look.id;
    card.button->signal_clicked().connect([this, id] { set_profile(id); });
    monitors->pack_start(*card.button, Gtk::PACK_SHRINK);
    monitor_cards_.push_back(card);
  }
  list->pack_start(*monitors, Gtk::PACK_SHRINK);

  // More looks: every other built-in look and the custom profiles.
  more_button_.set_relief(Gtk::RELIEF_NONE);
  more_button_.get_style_context()->add_class("lcos-tcard");
  more_button_.get_style_context()->add_class("lcos-term-row");
  more_button_.set_focus_on_click(false);
  set_accessible_name(more_button_, "More looks");
  auto* more_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  // Three monitors, each overlapping the last; every one is a whole picture.
  auto* stack = Gtk::manage(new Gtk::Fixed());
  stack->set_size_request(72 + 2 * 20, 54);
  stack->set_valign(Gtk::ALIGN_CENTER);
  int stack_x = 0;
  for (const char* id : {"amber", "green", "paper-white"}) {
    stack->put(*thumbnail(preview_dir_ + "/row-" + id, 72, 54), stack_x, 0);
    stack_x += 20;
  }
  more_row->pack_start(*stack, Gtk::PACK_SHRINK);
  auto* more_words = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
  more_words->set_valign(Gtk::ALIGN_CENTER);
  more_title_ = make_label(_("More looks"));
  more_title_->get_style_context()->add_class("lcos-strong");
  more_detail_ = small_label("Amber, Green, Paper white, Plain, Modern…");
  more_detail_->set_ellipsize(Pango::ELLIPSIZE_END);
  more_detail_->set_max_width_chars(22);
  more_words->pack_start(*more_title_, Gtk::PACK_SHRINK);
  more_words->pack_start(*more_detail_, Gtk::PACK_SHRINK);
  more_row->pack_start(*more_words, Gtk::PACK_EXPAND_WIDGET);
  more_pill_ = make_pill(Pill{"14 more ▾", PillTone::Neutral});
  more_row->pack_end(*more_pill_, Gtk::PACK_SHRINK);
  more_button_.add(*more_row);
  more_flow_.set_selection_mode(Gtk::SELECTION_NONE);
  more_flow_.set_homogeneous(true);
  more_flow_.set_min_children_per_line(2);
  more_flow_.set_max_children_per_line(4);
  more_flow_.set_column_spacing(8);
  more_flow_.set_row_spacing(8);
  set_accessible_name(more_flow_, "More looks");
  auto* popover_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  popover_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  popover_scroll->set_propagate_natural_width(true);
  popover_scroll->set_min_content_height(200);
  popover_scroll->set_max_content_height(420);
  popover_scroll->set_propagate_natural_height(true);
  popover_scroll->add(more_flow_);
  popover_scroll->set_border_width(8);
  more_popover_.add(*popover_scroll);
  popover_scroll->show_all();
  more_button_.set_popover(more_popover_);
  list->pack_start(more_button_, Gtk::PACK_SHRINK);
  list->set_valign(Gtk::ALIGN_START);
  top->add(*list);
  // The two halves are not tab stops of their own.
  for (int i = 0; i < 2; ++i) {
    if (auto* child = top->get_child_at_index(i)) {
      child->set_can_focus(false);
    }
  }
  body->pack_start(*top, Gtk::PACK_SHRINK);

  // Effects strength: slider, then the same corner at Off, Half and Full.
  auto* effects = Gtk::manage(new Gtk::FlowBox());
  effects->set_selection_mode(Gtk::SELECTION_NONE);
  effects->set_min_children_per_line(1);
  effects->set_max_children_per_line(2);
  effects->set_column_spacing(18);
  effects->set_row_spacing(8);
  set_accessible_name(*effects, "Effects strength");
  auto* slider = make_vbox(4);
  slider->set_size_request(240, -1);
  auto* heading = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  auto* strength_title = make_label(_("Effects strength"));
  strength_title->get_style_context()->add_class("lcos-strong");
  strength_title->set_mnemonic_widget(strength_);
  heading->pack_start(*strength_title, Gtk::PACK_SHRINK);
  slider->pack_start(*heading, Gtk::PACK_SHRINK);
  auto* scale_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  strength_.set_range(0, 100);
  strength_.set_increments(5, 10);
  strength_.set_digits(0);
  strength_.set_draw_value(false);
  strength_.set_hexpand(true);
  strength_.add_mark(50, Gtk::POS_BOTTOM, "");
  name_control(strength_, "Effects strength");
  guard_scroll_unless_focused(strength_);
  scale_line->pack_start(strength_, Gtk::PACK_EXPAND_WIDGET);
  strength_value_ = make_label("100 %");
  strength_value_->set_width_chars(5);
  strength_value_->set_xalign(1);
  scale_line->pack_start(*strength_value_, Gtk::PACK_SHRINK);
  slider->pack_start(*scale_line, Gtk::PACK_SHRINK);
  auto* hint = small_label(kSettingsHint);
  hint->set_line_wrap(true);
  hint->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  hint->set_width_chars(24);
  hint->set_max_width_chars(44);
  slider->pack_start(*hint, Gtk::PACK_SHRINK);
  effects->add(*slider);
  auto* levels = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  const char* level_names[] = {"Off · 0 %", "Half · 50 %", "Full · 100 %"};
  static const int level_values[] = {0, 50, 100};
  for (int i = 0; i < 3; ++i) {
    auto* button = Gtk::manage(new Gtk::Button());
    button->set_relief(Gtk::RELIEF_NONE);
    button->get_style_context()->add_class("lcos-tcard");
    button->set_focus_on_click(false);
    set_accessible_name(*button, std::string("Effects strength ") + level_names[i]);
    auto* box = make_vbox(4);
    strength_images_[i] = Gtk::manage(new PreviewPicture(112, 84));
    strength_images_[i]->set_halign(Gtk::ALIGN_CENTER);
    box->pack_start(*strength_images_[i], Gtk::PACK_SHRINK);
    auto* caption = small_label(level_names[i]);
    caption->set_halign(Gtk::ALIGN_CENTER);
    box->pack_start(*caption, Gtk::PACK_SHRINK);
    button->add(*box);
    const int value = level_values[i];
    button->signal_clicked().connect([this, value] { strength_.set_value(value); });
    strength_cards_[i] = button;
    levels->pack_start(*button, Gtk::PACK_SHRINK);
  }
  effects->add(*levels);
  strength_.signal_value_changed().connect([this] {
    const int value = static_cast<int>(std::lround(strength_.get_value()));
    strength_value_->set_text(std::to_string(value) + " %");
    update_preview();
    for (int i = 0; i < 3; ++i) {
      set_selected(*strength_cards_[i], nullptr, value == level_values[i]);
    }
    if (freeze_ == 0) {
      settings_.set_int("effects-intensity", value);
      save_soon();
    }
  });
  auto* rule = Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL));
  rule->get_style_context()->add_class("lcos-term-rule");
  body->pack_start(*rule, Gtk::PACK_SHRINK);
  body->pack_start(*effects, Gtk::PACK_SHRINK);

  auto* card = make_frame(_("Monitor"), *body);
  // The card title carries the help line, as in the mockup.
  if (auto* head = dynamic_cast<Gtk::Box*>(card->get_children().front())) {
    auto* tail = small_label("— pick the screen your Terminal pretends to be");
    tail->set_valign(Gtk::ALIGN_CENTER);
    head->pack_start(*tail, Gtk::PACK_SHRINK);
  }
  return card;
}

Gtk::Widget* TerminalPage::build_screen_card() {
  auto* grid = Gtk::manage(new Gtk::Grid());
  grid->set_row_spacing(10);
  grid->set_column_spacing(16);
  int row = 0;

  quality_ = make_choice("Animation quality",
                         {{"auto", _("Auto")}, {"full", _("Full")}, {"reduced", _("Reduced")}, {"static", _("Static")}},
                         [this](const std::string& id) {
                           settings_.set_string("effects-quality", id);
                           set_choice(quality_, id);
                           save_now();
                         });
  auto* quality_note = small_label(
      "Auto keeps it lighter on computers without a graphics card. Static never animates, so it uses no CPU "
      "when idle.");
  add_row(*grid, row, _("Animation quality"), _("How much the screen moves."), *quality_.box, quality_note);

  frame_ = make_choice("Monitor case", {{"default", _("Monitor default")}, {"on", _("On")}, {"off", _("Off")}},
                       [this](const std::string& id) {
                         if (id == "default") {
                           settings_.remove("frame");
                         } else {
                           settings_.set_bool("frame", id == "on");
                         }
                         set_choice(frame_, id);
                         save_now();
                         refresh_look();
                       });
  frame_note_ = small_label("");
  add_row(*grid, row, _("Monitor case"), _("The plastic frame around the screen."), *frame_.box, frame_note_);

  auto* animation_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 18));
  animation_.set_valign(Gtk::ALIGN_CENTER);
  animation_.set_halign(Gtk::ALIGN_START);
  animation_line->pack_start(animation_, Gtk::PACK_SHRINK);
  auto* frames = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 4));
  const char* steps[] = {"Line", "Opens", "Glow", "Ready"};
  for (int i = 0; i < 4; ++i) {
    if (i > 0) {
      auto* arrow = small_label("›");
      arrow->set_valign(Gtk::ALIGN_CENTER);
      frames->pack_start(*arrow, Gtk::PACK_SHRINK);
    }
    auto* step = make_vbox(2);
    step->pack_start(*thumbnail(preview_dir_ + "/warm-" + std::to_string(i + 1), 72, 54),
                     Gtk::PACK_SHRINK);
    auto* name = small_label(steps[i]);
    name->set_halign(Gtk::ALIGN_CENTER);
    step->pack_start(*name, Gtk::PACK_SHRINK);
    frames->pack_start(*step, Gtk::PACK_SHRINK);
  }
  animation_line->pack_start(*frames, Gtk::PACK_SHRINK);
  auto* animation_note = small_label(
      "The screen warms up when a window opens, then shrinks to a dot when it closes. Only on looks with CRT "
      "effects (not Plain). Off when your desktop has animations turned off.");
  add_row(*grid, row, _("Power-on animation"), _("When a window opens or closes."), *animation_line,
          animation_note);
  name_control(animation_, "Power-on animation");
  animation_.property_active().signal_changed().connect([this] {
    if (freeze_ == 0) {
      settings_.set_bool("crt-animation", animation_.get_active());
      save_now();
    }
  });
  return make_frame(_("Screen"), *grid);
}

Gtk::Widget* TerminalPage::build_text_card() {
  auto* grid = Gtk::manage(new Gtk::Grid());
  grid->set_row_spacing(10);
  grid->set_column_spacing(16);
  int row = 0;

  font_flow_.set_selection_mode(Gtk::SELECTION_NONE);
  font_flow_.set_homogeneous(true);
  font_flow_.set_min_children_per_line(1);
  font_flow_.set_max_children_per_line(6);
  font_flow_.set_column_spacing(8);
  font_flow_.set_row_spacing(8);
  set_accessible_name(font_flow_, "Terminal fonts");
  const auto families = installed_families(*this);
  const char* fonts[] = {"", "DejaVu Sans Mono", "IBM 3270", "Px IBM VGA8", "Terminus (TTF)", "Inconsolata"};
  for (const char* family : fonts) {
    FontCard card;
    card.family = family;
    card.installed = card.family.empty() || families.count(card.family) > 0;
    card.button = Gtk::manage(new Gtk::Button());
    card.button->set_relief(Gtk::RELIEF_NONE);
    card.button->get_style_context()->add_class("lcos-tcard");
    card.button->set_focus_on_click(false);
    const Glib::ustring title = card.family.empty() ? Glib::ustring(_("Monitor's font")) : Glib::ustring(family);
    set_accessible_name(*card.button, title);
    auto* box = make_vbox(2);
    auto* swatch = make_vbox(0);
    swatch->get_style_context()->add_class("lcos-term-swatch");
    card.big = make_label("");
    card.sample = make_label("");
    swatch->pack_start(*card.big, Gtk::PACK_SHRINK);
    swatch->pack_start(*card.sample, Gtk::PACK_SHRINK);
    box->pack_start(*swatch, Gtk::PACK_SHRINK);
    auto* name = small_label(title, "lcos-dim");
    name->set_ellipsize(Pango::ELLIPSIZE_END);
    name->set_max_width_chars(16);
    box->pack_start(*name, Gtk::PACK_SHRINK);
    if (!card.family.empty()) {
      card.big->set_markup(font_markup(card.family, "Aa", "x-large"));
      card.sample->set_markup(font_markup(card.family, "Hello, LCOS!", "small"));
    }
    if (!card.installed) {
      card.button->set_sensitive(false);
      card.button->set_tooltip_text(_("This font is not installed."));
      name->set_text(title + " — not installed");
    }
    auto* overlay = Gtk::manage(new Gtk::Overlay());
    overlay->add(*box);
    if (card.family.empty()) {
      auto* badge = make_pill(Pill{_("Default"), PillTone::Neutral});
      badge->set_halign(Gtk::ALIGN_END);
      badge->set_valign(Gtk::ALIGN_START);
      badge->set_margin_top(2);
      badge->set_margin_end(22);
      overlay->add_overlay(*badge);
    }
    card.check = check_badge();
    overlay->add_overlay(*card.check);
    card.button->add(*overlay);
    const std::string chosen = card.family;
    card.button->signal_clicked().connect([this, chosen] {
      if (freeze_ > 0) {
        return;
      }
      if (chosen.empty()) {
        settings_.remove("font");
      } else {
        settings_.set_string("font", chosen);
      }
      save_now();
      refresh_look();
    });
    font_flow_.add(*card.button);
    font_cards_.push_back(card);
  }
  // The font cards use the whole card width, as in the mockup.
  font_flow_.set_hexpand(true);
  grid->attach(font_flow_, 0, row++, 2, 1);

  auto* size_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  size_.set_range(6, 72);
  size_.set_increments(1, 4);
  size_.set_digits(0);
  size_.set_numeric(true);
  size_.set_width_chars(4);
  size_line->pack_start(size_, Gtk::PACK_SHRINK);
  size_note_ = small_label("");
  size_note_->set_valign(Gtk::ALIGN_CENTER);
  size_line->pack_start(*size_note_, Gtk::PACK_SHRINK);
  size_reset_ = make_row_link(_("Use the look's size"), "Use the look's own text size");
  size_reset_->set_no_show_all(true);
  size_reset_->signal_clicked().connect([this] {
    settings_.remove("font-px");
    save_now();
    refresh_look();
  });
  size_line->pack_start(*size_reset_, Gtk::PACK_SHRINK);
  add_row(*grid, row, _("Text size"), _("In pixels. The monitor look sets its own size."), *size_line);
  name_control(size_, "Text size");
  // An emptied box means "use the look's size", the same as the link above,
  // so the key is removed instead of being clamped to the smallest size.
  size_.signal_input().connect([this](double* new_value) -> int {
    std::string text = size_.get_text();
    text.erase(0, text.find_first_not_of(" \t\r\n"));
    text.erase(text.find_last_not_of(" \t\r\n") + 1);
    if (!text.empty() || freeze_ > 0) {
      return 0;
    }
    *new_value = size_.get_value();
    if (settings_.has("font-px")) {
      size_clearing_ = true;
      settings_.remove("font-px");
      save_now();
      // The box shows the look's own size again once this input is done.
      Glib::signal_idle().connect_once(sigc::track_obj(
          [this] {
            size_clearing_ = false;
            refresh_look();
          },
          *this));
    }
    return 1;
  });
  size_.signal_value_changed().connect([this] {
    if (freeze_ == 0 && !size_clearing_) {
      settings_.set_int("font-px", size_.get_value_as_int());
      save_soon();
      size_reset_->show();
    }
  });

  auto* cursor_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 18));
  cursor_.box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  set_accessible_name(*cursor_.box, "Cursor shape");
  const std::pair<const char*, const char*> shapes[] = {{"block", "Block"}, {"underline", "Underline"}, {"bar", "Bar"}};
  for (const auto& shape : shapes) {
    auto* button = Gtk::manage(new Gtk::Button());
    button->set_relief(Gtk::RELIEF_NONE);
    button->get_style_context()->add_class("lcos-tcard");
    button->set_focus_on_click(false);
    set_accessible_name(*button, std::string("Cursor shape: ") + shape.second);
    auto* box = make_vbox(3);
    box->pack_start(*thumbnail(preview_dir_ + "/cursor-" + shape.first, 64, 32), Gtk::PACK_SHRINK);
    auto* name = small_label(shape.second, "lcos-dim");
    name->set_halign(Gtk::ALIGN_CENTER);
    box->pack_start(*name, Gtk::PACK_SHRINK);
    button->add(*box);
    const std::string id = shape.first;
    button->signal_clicked().connect([this, id] {
      if (freeze_ > 0) {
        return;
      }
      settings_.set_string("cursor-shape", id);
      save_now();
      refresh();
    });
    cursor_.box->pack_start(*button, Gtk::PACK_SHRINK);
    cursor_.ids.push_back(id);
    cursor_.buttons.push_back(button);
  }
  cursor_line->pack_start(*cursor_.box, Gtk::PACK_SHRINK);
  auto* blink_box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  blink_box->set_valign(Gtk::ALIGN_CENTER);
  blink_.set_valign(Gtk::ALIGN_CENTER);
  blink_box->pack_start(blink_, Gtk::PACK_SHRINK);
  auto* blink_label = make_label(_("Blink"));
  blink_label->set_mnemonic_widget(blink_);
  blink_box->pack_start(*blink_label, Gtk::PACK_SHRINK);
  set_accessible_name(blink_, "Blink the cursor");
  cursor_line->pack_start(*blink_box, Gtk::PACK_SHRINK);
  add_row(*grid, row, _("Cursor"), _("The blinking mark where you type."), *cursor_line);
  blink_.property_active().signal_changed().connect([this] {
    if (freeze_ == 0) {
      settings_.set_bool("cursor-blink", blink_.get_active());
      save_now();
    }
  });
  return make_frame(_("Text"), *grid);
}

Gtk::Widget* TerminalPage::build_behavior_card() {
  auto* grid = Gtk::manage(new Gtk::Grid());
  grid->set_row_spacing(10);
  grid->set_column_spacing(16);
  int row = 0;

  history_ = make_choice("History", {{"1000", "1,000"}, {"5000", "5,000"}, {"20000", "20,000"},
                                     {"50000", "50,000"}, {"100000", "100,000"}},
                         [this](const std::string& id) {
                           settings_.set_int("scrollback-lines", std::stoll(id));
                           save_now();
                           refresh();
                         });
  history_note_ = small_label("");
  add_row(*grid, row, _("History"), _("Lines you can scroll back through."), *history_.box, history_note_);

  scrollbar_ = make_choice("Scroll bar", {{"auto", _("Automatic")}, {"on", _("On")}, {"off", _("Off")}},
                           [this](const std::string& id) {
                             if (id == "auto") {
                               settings_.remove("scrollbar");
                             } else {
                               settings_.set_string("scrollbar", id);
                             }
                             set_choice(scrollbar_, id);
                             save_now();
                           });
  auto* scrollbar_note = small_label("Automatic hides it on monitor looks so the screen stays clean.");
  add_row(*grid, row, _("Scroll bar"), "", *scrollbar_.box, scrollbar_note);

  auto* menubar_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  menubar_line->pack_start(menubar_, Gtk::PACK_SHRINK);
  menubar_.set_valign(Gtk::ALIGN_CENTER);
  menubar_line->pack_start(*make_label(_("Show File, Edit, View and Help")), Gtk::PACK_SHRINK);
  auto* menubar_note = small_label("Ctrl+Shift+M shows or hides it in any window.");
  add_row(*grid, row, _("Menu bar"), "", *menubar_line, menubar_note);
  name_control(menubar_, "Menu bar");
  menubar_.property_active().signal_changed().connect([this] {
    if (freeze_ == 0) {
      settings_.set_bool("menubar", menubar_.get_active());
      save_now();
    }
  });

  auto* paste_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  paste_.set_valign(Gtk::ALIGN_CENTER);
  paste_line->pack_start(paste_, Gtk::PACK_SHRINK);
  paste_line->pack_start(*make_label(_("Several lines, or anything that runs sudo")), Gtk::PACK_SHRINK);
  add_row(*grid, row, _("Ask before pasting"), "", *paste_line);
  name_control(paste_, "Ask before pasting");
  paste_.property_active().signal_changed().connect([this] {
    if (freeze_ == 0) {
      settings_.set_bool("confirm-paste", paste_.get_active());
      save_now();
    }
  });

  on_exit_ = make_choice("When a program ends",
                         {{"close", _("Close the window")}, {"hold", _("Keep it open")},
                          {"hold-on-error", _("Keep open after an error")}},
                         [this](const std::string& id) {
                           settings_.set_string("on-exit", id);
                           set_choice(on_exit_, id);
                           save_now();
                         });
  add_row(*grid, row, _("When a program ends"), _("Your shell, or a command started with -e."), *on_exit_.box);

  auto* bells = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 16));
  bell_visual_.set_label(_("Flash the screen"));
  bell_urgent_.set_label(_("Flash the taskbar button"));
  bell_audible_.set_label(_("Beep"));
  for (auto* check : {&bell_visual_, &bell_urgent_, &bell_audible_}) {
    check->set_use_underline(false);
    bells->pack_start(*check, Gtk::PACK_SHRINK);
    check->signal_toggled().connect([this] {
      if (freeze_ > 0) {
        return;
      }
      TerminalBell bell;
      bell.visual = bell_visual_.get_active();
      bell.urgent = bell_urgent_.get_active();
      bell.audible = bell_audible_.get_active();
      settings_.set_string("bell", terminal_bell_text(bell));
      save_now();
    });
  }
  add_row(*grid, row, _("Bell"), _("How Terminal gets your attention."), *bells);
  return make_frame(_("Windows and behavior"), *grid);
}

Gtk::Widget* TerminalPage::build_advanced() {
  auto* outer = make_vbox(0);
  outer->get_style_context()->add_class("lcos-group");
  auto* label = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  auto* title = make_label(_("Advanced"));
  title->get_style_context()->add_class("lcos-group-title");
  label->pack_start(*title, Gtk::PACK_SHRINK);
  label->pack_start(*small_label("— rendering, frame rate, CPU limit, login shell, start folder"), Gtk::PACK_SHRINK);
  advanced_.set_label_widget(*label);
  advanced_.set_expanded(false);
  advanced_.get_style_context()->add_class("lcos-more");

  FormGrid form;
  renderer_.append("auto", _("Automatic"));
  renderer_.append("gl", _("OpenGL"));
  renderer_.append("cpu", _("Software (no graphics card)"));
  form.add(_("Renderer"), renderer_);
  effects_fps_.set_range(5, 60);
  effects_fps_.set_increments(1, 5);
  form.add(_("Animation frames per second"), effects_fps_);
  max_fps_.set_range(10, 240);
  max_fps_.set_increments(5, 30);
  form.add(_("Text updates per second (at most)"), max_fps_);
  cpu_budget_.set_range(0, 100);
  cpu_budget_.set_increments(1, 5);
  form.add(_("CPU limit for effects (%, 0 = none)"), cpu_budget_);
  threads_.set_range(1, 16);
  threads_.set_increments(1, 2);
  form.add(_("Software effects threads"), threads_);
  pause_unfocused_.set_label(_("Pause the animation while the window is in the background"));
  form.add_control(pause_unfocused_);
  login_shell_.set_label(_("Start the shell as a login shell"));
  form.add_control(login_shell_);
  cwd_.set_placeholder_text(_("Your home folder"));
  form.add(_("Start folder"), cwd_);
  word_chars_.set_placeholder_text(_("Terminal default"));
  form.add(_("Double-click selects these characters too"), word_chars_);
  auto* note = make_note(_("The CPU limit and threads apply only when there is no graphics card (software "
                           "rendering)."));
  form.add_full(*note);
  form.grid().set_margin_start(12);
  form.grid().set_margin_end(6);
  form.grid().set_margin_top(8);
  form.grid().set_margin_bottom(6);
  advanced_.add(form.grid());

  renderer_.signal_changed().connect([this] {
    if (freeze_ == 0 && !renderer_.get_active_id().empty()) {
      settings_.set_string("renderer", renderer_.get_active_id());
      save_now();
    }
  });
  auto spin = [this](Gtk::SpinButton& button, const char* key) {
    button.set_digits(0);
    button.set_numeric(true);
    button.signal_value_changed().connect([this, &button, key] {
      if (freeze_ == 0) {
        settings_.set_int(key, button.get_value_as_int());
        save_soon();
      }
    });
  };
  spin(effects_fps_, "effects-fps");
  spin(max_fps_, "max-fps");
  spin(cpu_budget_, "cpu-budget");
  spin(threads_, "threads");
  pause_unfocused_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      settings_.set_bool("pause-unfocused", pause_unfocused_.get_active());
      save_now();
    }
  });
  login_shell_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      settings_.set_bool("login-shell", login_shell_.get_active());
      save_now();
    }
  });
  auto text = [this](Gtk::Entry& entry, const char* key) {
    auto commit = [this, &entry, key] {
      if (freeze_ > 0) {
        return;
      }
      const std::string value = entry.get_text();
      if (value.empty()) {
        settings_.remove(key);
      } else {
        settings_.set_string(key, value);
      }
      save_now();
    };
    entry.signal_activate().connect(commit);
    entry.signal_focus_out_event().connect([commit](GdkEventFocus*) {
      commit();
      return false;
    });
  };
  text(cwd_, "cwd");
  text(word_chars_, "word-chars");
  outer->pack_start(advanced_, Gtk::PACK_SHRINK);
  return outer;
}

void TerminalPage::rebuild_more_looks() {
  for (auto* child : more_flow_.get_children()) {
    more_flow_.remove(*child);
    delete child;
  }
  more_cards_.clear();
  auto add_card = [this](const std::string& id, const Glib::ustring& title, const std::string& image) {
    LookCard card;
    card.id = id;
    card.button = Gtk::manage(new Gtk::Button());
    card.button->set_relief(Gtk::RELIEF_NONE);
    card.button->get_style_context()->add_class("lcos-tcard");
    card.button->set_focus_on_click(false);
    set_accessible_name(*card.button, title);
    auto* box = make_vbox(3);
    if (!image.empty()) {
      box->pack_start(*thumbnail(image, 112, 84), Gtk::PACK_SHRINK);
    } else {
      auto* blank = Gtk::manage(new Gtk::Label(_("Custom look\n(no preview)")));
      blank->set_justify(Gtk::JUSTIFY_CENTER);
      blank->set_size_request(112, 84);
      blank->get_style_context()->add_class("lcos-term-blank");
      box->pack_start(*blank, Gtk::PACK_SHRINK);
    }
    auto* name = small_label(title, "lcos-dim");
    name->set_halign(Gtk::ALIGN_CENTER);
    name->set_ellipsize(Pango::ELLIPSIZE_END);
    name->set_max_width_chars(16);
    box->pack_start(*name, Gtk::PACK_SHRINK);
    auto* overlay = Gtk::manage(new Gtk::Overlay());
    overlay->add(*box);
    card.check = check_badge();
    overlay->add_overlay(*card.check);
    card.button->add(*overlay);
    card.button->signal_clicked().connect([this, id] {
      more_popover_.popdown();
      set_profile(id);
    });
    more_flow_.add(*card.button);
    more_cards_.push_back(card);
  };
  int count = 0;
  for (const auto& look : terminal_looks()) {
    if (look.monitor) {
      continue;
    }
    Glib::ustring title = look.label;
    if (look.id == std::string(kTerminalDefaultLook)) {
      title += " (default)";
    }
    add_card(look.id, title, preview_file("card", look.id, 100));
    ++count;
  }
  for (const auto& name : list_terminal_custom_profiles(terminal_profiles_dir())) {
    add_card(terminal_custom_id(name), name, "");
    ++count;
  }
  const std::string current = current_profile();
  const std::string custom = terminal_custom_name(current);
  if (!custom.empty() &&
      std::none_of(more_cards_.begin(), more_cards_.end(), [&](const LookCard& c) { return c.id == current; })) {
    add_card(current, custom + " (missing)", "");
    ++count;
  }
  more_flow_.show_all();
  set_pill(*more_pill_, Pill{std::to_string(count) + " more ▾", PillTone::Neutral});
}

// The big picture and the three strength cards. The strength slider picks the
// nearest captured level (0, 50 or 100 %); pictures are never blended.
void TerminalPage::update_preview() {
  const std::string profile = current_profile();
  const TerminalLook* look = find_terminal_look(profile);
  const int value = static_cast<int>(std::lround(strength_.get_value()));
  const int snapped = value < 25 ? 0 : (value < 75 ? 50 : 100);
  if (look != nullptr) {
    preview_->set_picture(preview_file("big", look->id, snapped),
                          "No preview pictures are installed. Open a Terminal to see this look.");
  } else {
    preview_->set_picture("", "Custom look “" + terminal_custom_name(profile) +
                                  "”. There is no preview picture for it; Open a Terminal to see it.");
  }
  for (int i = 0; i < 3; ++i) {
    const int level = i == 0 ? 0 : (i == 1 ? 50 : 100);
    strength_images_[i]->set_picture(look != nullptr ? preview_file("card", look->id, level) : std::string());
  }
}

std::string TerminalPage::current_profile() const {
  std::string id = settings_.get_string("profile", kTerminalDefaultLook);
  return id.empty() ? std::string(kTerminalDefaultLook) : id;
}

void TerminalPage::set_profile(const std::string& id) {
  if (freeze_ > 0) {
    return;
  }
  settings_.set_string("profile", id);
  save_now();
  refresh_look();
}

void TerminalPage::load() {
  // Re-reading the file must not throw away a change that is still waiting
  // to be written (review M2).
  flush_pending_save();
  std::string error;
  readable_ = settings_.load_file(path_, &error);
  if (!readable_) {
    error_note_->set_text("Lunduke Terminal's settings file could not be read (" + error + "). Command Center "
                          "will not change it. Fix or remove " + path_ + " and come back to this page.");
    error_note_->show();
  } else {
    error_note_->hide();
    last_written_ = settings_.to_data();
  }
  if (!monitor_ && !path_.empty()) {
    try {
      monitor_ = Gio::File::create_for_path(path_)->monitor_file();
      monitor_->signal_changed().connect(sigc::mem_fun(*this, &TerminalPage::on_file_changed));
    } catch (const Glib::Error&) {
    }
  }
  rebuild_more_looks();
  refresh();
}

void TerminalPage::on_file_changed(const Glib::RefPtr<Gio::File>&, const Glib::RefPtr<Gio::File>&,
                                   Gio::FileMonitorEvent event) {
  if (event != Gio::FILE_MONITOR_EVENT_CHANGES_DONE_HINT && event != Gio::FILE_MONITOR_EVENT_CREATED &&
      event != Gio::FILE_MONITOR_EVENT_DELETED) {
    return;
  }
  std::string text;
  try {
    text = Glib::file_get_contents(path_);
  } catch (const Glib::Error&) {
  }
  if (text == last_written_ || save_timer_.connected()) {
    return;
  }
  // The Terminal's own Settings window (or an editor) saved it: show that.
  load();
}

void TerminalPage::save_now() {
  if (save_timer_.connected()) {
    save_timer_.disconnect();
  }
  if (!readable_) {
    return;
  }
  std::string error;
  last_written_ = settings_.to_data();
  if (!settings_.save_file(path_, &error)) {
    error_note_->set_text("Could not save Lunduke Terminal's settings: " + error);
    error_note_->show();
  } else if (error_note_->get_visible()) {
    error_note_->hide();
  }
}

void TerminalPage::save_soon() {
  if (save_timer_.connected()) {
    save_timer_.disconnect();
  }
  save_timer_ = Glib::signal_timeout().connect(
      [this] {
        save_now();
        return false;
      },
      300);
}

void TerminalPage::refresh() {
  Freeze freeze(freeze_);
  for (auto* widget : std::initializer_list<Gtk::Widget*>{&strength_, quality_.box, frame_.box, &animation_,
                                                            &font_flow_, &size_, cursor_.box, &blink_,
                                                            history_.box, scrollbar_.box, &menubar_, &paste_,
                                                            on_exit_.box, &advanced_}) {
    widget->set_sensitive(readable_);
  }
  for (auto& card : monitor_cards_) {
    card.button->set_sensitive(readable_);
  }
  more_button_.set_sensitive(readable_);
  for (auto* check : {&bell_visual_, &bell_urgent_, &bell_audible_}) {
    check->set_sensitive(readable_);
  }
  strength_.set_value(static_cast<double>(std::max(0LL, std::min(100LL, settings_.get_int("effects-intensity", 100)))));
  strength_value_->set_text(std::to_string(static_cast<int>(strength_.get_value())) + " %");
  set_choice(quality_, settings_.get_string("effects-quality", "auto"));
  animation_.set_active(settings_.get_bool("crt-animation", true));
  const std::string shape = settings_.get_string("cursor-shape", "block");
  for (std::size_t i = 0; i < cursor_.ids.size(); ++i) {
    set_selected(*cursor_.buttons[i], nullptr, cursor_.ids[i] == shape);
  }
  blink_.set_active(settings_.get_bool("cursor-blink", false));
  const long long lines = clamp_terminal_history(settings_.get_int("scrollback-lines", kTerminalDefaultHistory));
  set_choice(history_, std::to_string(lines));
  history_note_->set_text(terminal_history_note(lines));
  std::string bar = settings_.get_string("scrollbar", "auto");
  if (bar == "true" || bar == "1") {
    bar = "on";
  } else if (bar == "false" || bar == "0") {
    bar = "off";
  } else if (bar != "on" && bar != "off") {
    bar = "auto";
  }
  set_choice(scrollbar_, bar);
  menubar_.set_active(settings_.get_bool("menubar", true));
  paste_.set_active(settings_.get_bool("confirm-paste", true));
  set_choice(on_exit_, settings_.get_string("on-exit", "hold-on-error"));
  const TerminalBell bell = settings_.has("bell") ? parse_terminal_bell(settings_.get_string("bell", "urgent"))
                                                  : TerminalBell{};
  bell_visual_.set_active(bell.visual);
  bell_urgent_.set_active(bell.urgent);
  bell_audible_.set_active(bell.audible);

  renderer_.set_active_id(settings_.get_string("renderer", "auto"));
  if (renderer_.get_active_row_number() < 0) {
    renderer_.set_active_id("auto");
  }
  effects_fps_.set_value(static_cast<double>(settings_.get_int("effects-fps", 20)));
  max_fps_.set_value(static_cast<double>(settings_.get_int("max-fps", 60)));
  cpu_budget_.set_value(settings_.get_double("cpu-budget", 15));
  threads_.set_value(static_cast<double>(settings_.get_int("threads", 4)));
  pause_unfocused_.set_active(settings_.get_bool("pause-unfocused", true));
  login_shell_.set_active(settings_.get_bool("login-shell", false));
  cwd_.set_text(settings_.get_string("cwd", ""));
  word_chars_.set_text(settings_.get_string("word-chars", ""));
  refresh_look();
}

void TerminalPage::refresh_look() {
  Freeze freeze(freeze_);
  const std::string profile = current_profile();
  const TerminalLook* look = find_terminal_look(profile);
  const std::string custom = terminal_custom_name(profile);
  for (auto& card : monitor_cards_) {
    const bool selected = card.id == profile;
    set_selected(*card.button, card.check, selected);
    const TerminalLook* own = find_terminal_look(card.id);
    set_pill(*card.pill, selected ? Pill{_("In use"), PillTone::On}
                                  : Pill{std::to_string(own->cols) + " × " + std::to_string(own->rows),
                                         PillTone::Neutral});
  }
  for (auto& card : more_cards_) {
    set_selected(*card.button, card.check, card.id == profile);
  }
  const bool other = look == nullptr || !look->monitor;
  set_selected(more_button_, nullptr, other);
  if (other) {
    more_title_->set_text(look != nullptr ? look->label : (custom.empty() ? profile : custom));
    more_detail_->set_text(look != nullptr ? (profile == kTerminalDefaultLook ? "In use · the default look" : "In use")
                                           : "In use · custom look");
  } else {
    more_title_->set_text(_("More looks"));
    more_detail_->set_text("Amber, Green, Paper white, Plain, Modern…");
  }

  update_preview();

  const std::string font = settings_.get_string("font", "");
  const long long px = settings_.get_int("font-px", 0);
  const bool frame_set = settings_.has("frame");
  Glib::ustring caption = "Preview · ";
  if (look != nullptr) {
    caption += Glib::ustring(look->label) + " · " + std::to_string(look->cols) + " × " + std::to_string(look->rows) +
               " · " + (font.empty() ? look->font : font) + " font";
  } else {
    caption += custom + " (custom)";
  }
  if (look != nullptr && (!font.empty() || px > 0 || frame_set)) {
    caption += "\nThe picture shows the look's own font, size and case.";
  }
  preview_caption_->set_text(caption);

  // Monitor case.
  std::string frame_id = "default";
  if (frame_set) {
    frame_id = settings_.get_bool("frame", true) ? "on" : "off";
  }
  set_choice(frame_, frame_id);
  const bool bezel = look == nullptr || look->bezel_option;
  frame_.box->set_sensitive(readable_ && bezel);
  if (!bezel) {
    frame_note_->set_markup("<b>" + Glib::Markup::escape_text(look->name) +
                            "</b> is flat glass with no case, so this has no effect.");
  } else if (look != nullptr && look->monitor) {
    frame_note_->set_markup("<b>Monitor default</b> keeps the " + Glib::Markup::escape_text(look->name) +
                            "'s own case. <b>Off</b> shows just the glass.");
  } else {
    frame_note_->set_markup("<b>Monitor default</b> is no case for this look. <b>On</b> adds a plastic frame.");
  }

  // Fonts: the first card is the look's own.
  for (auto& card : font_cards_) {
    const bool selected = card.family.empty() ? font.empty() : card.family == font;
    set_selected(*card.button, card.check, selected);
    if (card.family.empty()) {
      const std::string family = look != nullptr ? look->font : "Monospace";
      card.big->set_markup(font_markup(family, "Aa", "x-large"));
      card.sample->set_markup(font_markup(family, "Hello, LCOS!", "small"));
    }
  }
  const int look_px = look != nullptr ? look->font_px : 16;
  size_.set_value(static_cast<double>(px > 0 ? px : look_px));
  size_note_->set_text("px · this look uses " + std::to_string(look_px) + " px");
  size_reset_->set_visible(px > 0);
}

void TerminalPage::prepare_screenshot(int index) {
  if (scroll_ == nullptr) {
    return;
  }
  auto adjustment = scroll_->get_vadjustment();
  adjustment->set_value(index == 0 ? adjustment->get_lower()
                                   : adjustment->get_upper() - adjustment->get_page_size());
}

}  // namespace lcos
