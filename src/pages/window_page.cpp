// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/window_page.hpp"
#include "i18n.hpp"

#include "logic/button_layout.hpp"
#include "logic/shortcuts.hpp"
#include "logic/wm_shortcuts.hpp"
#include "ui_util.hpp"

#include <gdk/gdkkeysyms.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/dialog.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/scrolledwindow.h>

#include <map>
#include <vector>

namespace lcos {
namespace {

constexpr const char* kChannel = kWmChannel;

class GrabDialog : public Gtk::Dialog {
 public:
  explicit GrabDialog(Gtk::Window& parent) : Gtk::Dialog("Window shortcut", parent, true) {
    auto* label = Gtk::manage(new Gtk::Label("Press the key combination. Escape cancels."));
    label->set_margin_top(16);
    label->set_margin_bottom(16);
    label->set_margin_start(16);
    label->set_margin_end(16);
    get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);
    // Space, Enter and Tab activate a focused button, and Cancel is the only
    // button here, so it would take those keys before the dialog can record
    // them as the shortcut (BryanLunduke/LCOS#219). Keep Cancel clickable
    // with the mouse but out of keyboard focus; Escape still cancels.
    Gtk::Widget* cancel = add_button(_("Cancel"), Gtk::RESPONSE_CANCEL);
    if (cancel != nullptr) {
      cancel->set_can_focus(false);
    }
    set_can_focus(true);
    set_default_size(420, 120);
    show_all();
  }

  std::string accel;

 protected:
  bool on_key_press_event(GdkEventKey* event) override {
    if (event->keyval == GDK_KEY_Escape) {
      response(Gtk::RESPONSE_CANCEL);
      return true;
    }
    if (event->is_modifier != 0) {
      return true;
    }
    const auto mods = static_cast<Gdk::ModifierType>(event->state) &
                      Gtk::AccelGroup::get_default_mod_mask();
    accel = Gtk::AccelGroup::name(event->keyval, mods);
    if (accel.empty()) {
      return true;
    }
    response(Gtk::RESPONSE_OK);
    return true;
  }
};

void prepare_scale(Gtk::Scale& scale, double lower, double upper, double step) {
  scale.set_range(lower, upper);
  scale.set_increments(step, step * 10);
  scale.set_digits(0);
  scale.set_value_pos(Gtk::POS_RIGHT);
  scale.set_hexpand(true);
}

}  // namespace

WindowPage::WindowPage(XfconfStore& store, Gtk::Window& parent)
    : store_(store),
      parent_(parent),
      click_focus_(_("Click to focus")),
      follow_focus_(_("Focus follows mouse")),
      focus_delay_(Gtk::ORIENTATION_HORIZONTAL),
      raise_delay_(Gtk::ORIENTATION_HORIZONTAL),
      snap_width_(Gtk::ORIENTATION_HORIZONTAL) {
  begin_mnemonic_page();
  follow_focus_.join_group(click_focus_);
  prepare_scale(focus_delay_, 5, 2000, 10);
  prepare_scale(raise_delay_, 5, 2000, 10);
  prepare_scale(snap_width_, 5, 100, 1);
  focus_new_.set_label(_("Automatically give focus to newly created windows"));
  raise_on_focus_.set_label(_("Automatically raise windows when they receive focus"));
  raise_on_click_.set_label(_("Raise window when clicking inside the application window"));
  snap_border_.set_label(_("Snap to screen borders"));
  snap_windows_.set_label(_("Snap to other windows"));
  box_move_.set_label(_("While moving"));
  box_resize_.set_label(_("While resizing"));
  double_click_.append("shade", _("Shade window"));
  double_click_.append("hide", _("Hide window"));
  double_click_.append("maximize", _("Maximize window"));
  double_click_.append("fill", _("Fill window"));
  double_click_.append("above", _("Always on top"));
  double_click_.append("none", _("Nothing"));

  pack_start(notebook_, Gtk::PACK_EXPAND_WIDGET);

  auto* focus = make_vbox(8);
  focus->set_border_width(0);
  FormGrid model(220);
  model.add_control(click_focus_);
  model.add_control(follow_focus_);
  model.add(_("Delay before focus (ms)"), focus_delay_);
  focus->pack_start(*make_frame(_("Focus model"), model.grid()), Gtk::PACK_SHRINK);
  FormGrid created(220);
  created.add_control(focus_new_);
  focus->pack_start(*make_frame(_("New window focus"), created.grid()), Gtk::PACK_SHRINK);
  FormGrid raise(220);
  raise.add_control(raise_on_focus_);
  raise.add(_("Delay before raising (ms)"), raise_delay_);
  focus->pack_start(*make_frame(_("Raise on focus"), raise.grid()), Gtk::PACK_SHRINK);
  FormGrid click(220);
  click.add_control(raise_on_click_);
  focus->pack_start(*make_frame(_("Raise on click"), click.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*focus), "Focus");

  auto* keys = make_vbox(8);
  keys->set_border_width(0);
  auto* caption = make_label(_("Shortcuts for window manager actions."));
  caption->set_line_wrap(true);
  keys->pack_start(*caption, Gtk::PACK_SHRINK);
  shortcuts_ = Gtk::ListStore::create(shortcut_columns_);
  shortcuts_view_.set_model(shortcuts_);
  set_accessible_name(shortcuts_view_, "Window manager shortcuts");
  shortcuts_view_.append_column(_("Action"), shortcut_columns_.label);
  shortcuts_view_.append_column(_("Shortcut"), shortcut_columns_.accel);
  shortcuts_view_.set_headers_visible(true);
  shortcuts_view_.get_column(0)->set_expand(true);
  shortcuts_view_.get_column(0)->set_resizable(true);
  auto* key_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*key_scroll);
  key_scroll->set_shadow_type(Gtk::SHADOW_IN);
  key_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  key_scroll->set_vexpand(true);
  key_scroll->set_min_content_height(120);
  key_scroll->add(shortcuts_view_);
  keys->pack_start(*key_scroll, Gtk::PACK_EXPAND_WIDGET);
  auto* buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  auto* edit = Gtk::manage(new Gtk::Button("Edit"));
  auto* clear = Gtk::manage(new Gtk::Button("Clear"));
  auto* reset = Gtk::manage(new Gtk::Button("Reset to defaults"));
  buttons->pack_start(*edit, Gtk::PACK_SHRINK);
  buttons->pack_start(*clear, Gtk::PACK_SHRINK);
  buttons->pack_start(*reset, Gtk::PACK_SHRINK);
  keys->pack_start(*buttons, Gtk::PACK_SHRINK);
  notebook_.append_page(*keys, "Keyboard");

  auto* advanced = make_vbox(8);
  advanced->set_border_width(0);
  auto* title_buttons = make_vbox(8);
  button_summary_ = make_label("");
  button_summary_->set_line_wrap(true);
  button_summary_->set_xalign(0);
  title_buttons->pack_start(*button_summary_, Gtk::PACK_SHRINK);
  auto* columns = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 16));
  auto make_side = [this](const char* side_caption, Gtk::ListBox& list, const char* across,
                          const char* across_label) {
    auto* column = make_vbox(4);
    auto* head = make_label(side_caption);
    head->get_style_context()->add_class("lcos-faint");
    list.set_selection_mode(Gtk::SELECTION_SINGLE);
    set_accessible_name(list, side_caption);
    auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
    scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    scroll->set_shadow_type(Gtk::SHADOW_IN);
    scroll->set_min_content_height(108);
    scroll->set_min_content_width(148);
    scroll->add(list);
    auto* actions = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 4));
    auto* up = Gtk::manage(new Gtk::Button("Up"));
    auto* down = Gtk::manage(new Gtk::Button("Down"));
    auto* move = Gtk::manage(new Gtk::Button(across_label));
    auto* hide = Gtk::manage(new Gtk::Button("Remove"));
    actions->pack_start(*up, Gtk::PACK_SHRINK);
    actions->pack_start(*down, Gtk::PACK_SHRINK);
    actions->pack_start(*move, Gtk::PACK_SHRINK);
    actions->pack_start(*hide, Gtk::PACK_SHRINK);
    column->pack_start(*head, Gtk::PACK_SHRINK);
    column->pack_start(*scroll, Gtk::PACK_SHRINK);
    column->pack_start(*actions, Gtk::PACK_SHRINK);
    up->signal_clicked().connect([this, &list] { apply_button_action(selected_button(list), "up"); });
    down->signal_clicked().connect([this, &list] { apply_button_action(selected_button(list), "down"); });
    move->signal_clicked().connect(
        [this, &list, across] { apply_button_action(selected_button(list), across); });
    hide->signal_clicked().connect([this, &list] { apply_button_action(selected_button(list), "hide"); });
    return column;
  };
  columns->pack_start(*make_side(_("Left of the title"), left_buttons_, "right", "Move right"),
                      Gtk::PACK_EXPAND_WIDGET);
  columns->pack_start(*make_side(_("Right of the title"), right_buttons_, "left", "Move left"),
                      Gtk::PACK_EXPAND_WIDGET);
  title_buttons->pack_start(*columns, Gtk::PACK_SHRINK);
  auto* hidden_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  auto* hidden_label = make_label(_("Not shown"));
  hidden_label->set_valign(Gtk::ALIGN_CENTER);
  auto* show_left = Gtk::manage(new Gtk::Button("Show on the left"));
  auto* show_right = Gtk::manage(new Gtk::Button("Show on the right"));
  hidden_row->pack_start(*hidden_label, Gtk::PACK_SHRINK);
  hidden_row->pack_start(hidden_buttons_, Gtk::PACK_SHRINK);
  hidden_row->pack_start(*show_left, Gtk::PACK_SHRINK);
  hidden_row->pack_start(*show_right, Gtk::PACK_SHRINK);
  title_buttons->pack_start(*hidden_row, Gtk::PACK_SHRINK);
  auto* button_note = make_note(
      _("Menu, stick, shade, hide, maximize, and close. The title sits between the two sides."));
  title_buttons->pack_start(*button_note, Gtk::PACK_SHRINK);
  show_left->signal_clicked().connect([this] {
    const std::string id = hidden_buttons_.get_active_id();
    if (!id.empty()) {
      apply_button_action(id[0], "left");
    }
  });
  show_right->signal_clicked().connect([this] {
    const std::string id = hidden_buttons_.get_active_id();
    if (!id.empty()) {
      apply_button_action(id[0], "right");
    }
  });
  advanced->pack_start(*make_frame(_("Title bar buttons"), *title_buttons), Gtk::PACK_SHRINK);
  FormGrid snap(180);
  snap.add_control(snap_border_);
  snap.add_control(snap_windows_);
  snap.add(_("Distance"), snap_width_);
  advanced->pack_start(*make_frame(_("Window snapping"), snap.grid()), Gtk::PACK_SHRINK);
  FormGrid hidden(180);
  hidden.add_control(box_move_);
  hidden.add_control(box_resize_);
  advanced->pack_start(*make_frame(_("Hide content of windows"), hidden.grid()), Gtk::PACK_SHRINK);
  FormGrid action(180);
  action.add(_("Action"), double_click_);
  advanced->pack_start(*make_frame(_("Double click action"), action.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*advanced), "Advanced");

  click_focus_.signal_toggled().connect([this] {
    if (freeze_ > 0 || !click_focus_.get_active()) {
      return;
    }
    store_.set_bool(kChannel, "/general/click_to_focus", true);
    focus_delay_.set_sensitive(false);
  });
  follow_focus_.signal_toggled().connect([this] {
    if (freeze_ > 0 || !follow_focus_.get_active()) {
      return;
    }
    store_.set_bool(kChannel, "/general/click_to_focus", false);
    focus_delay_.set_sensitive(true);
  });
  focus_delay_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_int(kChannel, "/general/focus_delay", static_cast<int>(focus_delay_.get_value()));
  });
  focus_new_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/focus_new", focus_new_.get_active());
  });
  raise_on_focus_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/raise_on_focus", raise_on_focus_.get_active());
    raise_delay_.set_sensitive(raise_on_focus_.get_active());
  });
  raise_delay_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_int(kChannel, "/general/raise_delay", static_cast<int>(raise_delay_.get_value()));
  });
  raise_on_click_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/raise_on_click", raise_on_click_.get_active());
  });
  snap_border_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/snap_to_border", snap_border_.get_active());
  });
  snap_windows_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/snap_to_windows", snap_windows_.get_active());
  });
  snap_width_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_int(kChannel, "/general/snap_width", static_cast<int>(snap_width_.get_value()));
  });
  box_move_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/box_move", box_move_.get_active());
  });
  box_resize_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    store_.set_bool(kChannel, "/general/box_resize", box_resize_.get_active());
  });
  double_click_.signal_changed().connect([this] {
    if (freeze_ > 0 || double_click_.get_active_id().empty()) {
      return;
    }
    store_.set_string(kChannel, "/general/double_click_action", double_click_.get_active_id());
  });
  edit->signal_clicked().connect(sigc::mem_fun(*this, &WindowPage::edit_shortcut));
  clear->signal_clicked().connect(sigc::mem_fun(*this, &WindowPage::clear_shortcut));
  reset->signal_clicked().connect(sigc::mem_fun(*this, &WindowPage::reset_shortcuts));
  shortcuts_view_.signal_row_activated().connect(
      [this](const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*) { edit_shortcut(); });

  load();
  load_shortcuts();
}

void WindowPage::on_page_shown() { load(); }

void WindowPage::load() {
  Freeze freeze(freeze_);
  const bool click = store_.get_bool(kChannel, "/general/click_to_focus", true);
  if (click) {
    click_focus_.set_active(true);
  } else {
    follow_focus_.set_active(true);
  }
  focus_delay_.set_sensitive(!click);
  focus_delay_.set_value(store_.get_int(kChannel, "/general/focus_delay", 250));
  focus_new_.set_active(store_.get_bool(kChannel, "/general/focus_new", true));
  raise_on_focus_.set_active(store_.get_bool(kChannel, "/general/raise_on_focus", false));
  raise_delay_.set_value(store_.get_int(kChannel, "/general/raise_delay", 250));
  raise_delay_.set_sensitive(raise_on_focus_.get_active());
  raise_on_click_.set_active(store_.get_bool(kChannel, "/general/raise_on_click", true));
  snap_border_.set_active(store_.get_bool(kChannel, "/general/snap_to_border", true));
  snap_windows_.set_active(store_.get_bool(kChannel, "/general/snap_to_windows", false));
  snap_width_.set_value(store_.get_int(kChannel, "/general/snap_width", 10));
  box_move_.set_active(store_.get_bool(kChannel, "/general/box_move", false));
  box_resize_.set_active(store_.get_bool(kChannel, "/general/box_resize", false));
  const std::string action =
      store_.get_string(kChannel, "/general/double_click_action", "maximize");
  double_click_.set_active_id(action);
  if (double_click_.get_active_row_number() < 0) {
    double_click_.set_active_id("maximize");
  }
  load_button_layout();
}

char WindowPage::selected_button(Gtk::ListBox& list) {
  auto* row = list.get_selected_row();
  if (row == nullptr) {
    return '\0';
  }
  const std::string name = row->get_name();
  return name.empty() ? '\0' : name[0];
}

void WindowPage::load_button_layout() {
  button_layout_ =
      parse_button_layout(store_.get_string(kChannel, "/general/button_layout", kDefaultButtonLayout));
  refresh_button_lists('\0');
}

void WindowPage::refresh_button_lists(char keep) {
  auto refill = [](Gtk::ListBox& list, const std::string& letters, char keep_code) {
    const std::vector<Gtk::Widget*> children = list.get_children();
    for (auto* child : children) {
      list.remove(*child);
      delete child;
    }
    Gtk::ListBoxRow* keep_row = nullptr;
    for (char code : letters) {
      auto* row = Gtk::manage(new Gtk::ListBoxRow());
      row->set_name(std::string(1, code));
      auto* label = Gtk::manage(new Gtk::Label(title_button_label(code)));
      label->set_halign(Gtk::ALIGN_START);
      label->set_margin_top(2);
      label->set_margin_bottom(2);
      label->set_margin_start(8);
      label->set_margin_end(8);
      row->add(*label);
      list.append(*row);
      if (code == keep_code) {
        keep_row = row;
      }
    }
    list.show_all();
    if (keep_row != nullptr) {
      list.select_row(*keep_row);
    }
  };
  refill(left_buttons_, button_layout_.left, keep);
  refill(right_buttons_, button_layout_.right, keep);
  const std::string hidden = hidden_title_buttons(button_layout_);
  const std::string previous = hidden_buttons_.get_active_id();
  hidden_buttons_.remove_all();
  for (char code : hidden) {
    hidden_buttons_.append(std::string(1, code), title_button_label(code));
  }
  if (!previous.empty() && hidden.find(previous[0]) != std::string::npos) {
    hidden_buttons_.set_active_id(previous);
  } else if (!hidden.empty()) {
    hidden_buttons_.set_active(0);
  }
  hidden_buttons_.set_sensitive(!hidden.empty());
  if (button_summary_ != nullptr) {
    auto names = [](const std::string& side) {
      if (side.empty()) {
        return std::string("none");
      }
      std::string text;
      for (char code : side) {
        if (!text.empty()) {
          text += ", ";
        }
        text += title_button_label(code);
      }
      return text;
    };
    button_summary_->set_text("Left: " + names(button_layout_.left) + "    ·    Title    ·    Right: " +
                              names(button_layout_.right));
  }
}

void WindowPage::apply_button_action(char code, const char* action) {
  if (freeze_ > 0 || code == '\0' || action == nullptr) {
    return;
  }
  button_layout_ = adjust_button_layout(button_layout_, code, action);
  store_.set_string(kChannel, "/general/button_layout", format_button_layout(button_layout_));
  const std::string op = action;
  const char keep = op == "hide" ? '\0' : code;
  refresh_button_lists(keep);
}

std::map<std::string, std::string> WindowPage::shortcut_values() const {
  std::map<std::string, std::string> values;
  for (const char* base : {kWmShortcutCustomBase, kWmShortcutDefaultBase}) {
    for (const auto& entry : store_.list(kWmShortcutChannel, base)) {
      if (entry.second.type == PropType::String) {
        values[entry.first] = entry.second.s;
      }
    }
  }
  return values;
}

void WindowPage::load_shortcuts() {
  shortcuts_->clear();
  for (const auto& binding : merge_wm_shortcuts(shortcut_values())) {
    auto row = shortcuts_->append();
    (*row)[shortcut_columns_.feature] = binding.feature;
    (*row)[shortcut_columns_.label] = binding.label;
    (*row)[shortcut_columns_.accel] = binding.accel;
  }
}

void WindowPage::apply_shortcut(const std::string& feature, const std::string& accel) {
  for (const auto& edit : plan_wm_shortcut(shortcut_values(), feature, accel)) {
    if (edit.action == WmShortcutAction::Reset) {
      store_.reset(kWmShortcutChannel, edit.property, false);
    } else {
      store_.set_string(kWmShortcutChannel, edit.property, edit.value);
    }
  }
  load_shortcuts();
}

void WindowPage::edit_shortcut() {
  auto iter = shortcuts_view_.get_selection()->get_selected();
  if (!iter) {
    return;
  }
  const std::string feature = static_cast<Glib::ustring>((*iter)[shortcut_columns_.feature]);
  const std::string label = static_cast<Glib::ustring>((*iter)[shortcut_columns_.label]);
  GrabDialog grab(parent_);
  grab.set_title(label);
  if (grab.run() != Gtk::RESPONSE_OK || grab.accel.empty()) {
    return;
  }
  std::map<std::string, std::string> commands;
  for (const auto& entry : store_.list(kShortcutsChannel, "/commands")) {
    if (entry.second.type == PropType::String) {
      commands[entry.first] = entry.second.s;
    }
  }
  std::map<std::string, std::string> xfwm;
  for (const auto& entry : store_.list(kWmChannel, "/")) {
    if (entry.second.type == PropType::String) {
      xfwm[entry.first] = entry.second.s;
    }
  }
  const auto hits = conflicting_shortcuts(grab.accel, commands, shortcut_values(), xfwm, "", feature);
  if (!hits.empty()) {
    std::string body = grab.accel + " is already used.";
    for (const auto& hit : hits) {
      body += "\n";
      body += hit.scope;
      body += ": ";
      body += hit.detail;
    }
    Gtk::MessageDialog dialog(parent_, "Replace the existing shortcut?", false,
                              Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
    dialog.set_secondary_text(body);
    dialog.add_button(_("Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("Replace"), Gtk::RESPONSE_OK);
    dialog.set_default_response(Gtk::RESPONSE_CANCEL);
    if (dialog.run() != Gtk::RESPONSE_OK) {
      return;
    }
  }
  apply_shortcut(feature, grab.accel);
}

void WindowPage::clear_shortcut() {
  auto iter = shortcuts_view_.get_selection()->get_selected();
  if (!iter) {
    return;
  }
  const std::string feature = static_cast<Glib::ustring>((*iter)[shortcut_columns_.feature]);
  apply_shortcut(feature, "");
}

void WindowPage::reset_shortcuts() {
  Gtk::MessageDialog dialog(parent_, "Reset window manager shortcuts?", false,
                            Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_YES_NO, true);
  dialog.set_secondary_text(_("Custom window-manager shortcuts from this visit can be restored with Cancel."));
  if (dialog.run() != Gtk::RESPONSE_YES) {
    return;
  }
  store_.reset(kWmShortcutChannel, kWmShortcutCustomBase, true);
  load_shortcuts();
}

void WindowPage::prepare_screenshot(int index) {
  if (index >= 0 && index < notebook_.get_n_pages()) {
    notebook_.set_current_page(index);
  }
}

std::string WindowPage::screenshot_suffix(int index) const {
  switch (index) {
    case 0:
      return "focus";
    case 1:
      return "keyboard";
    case 2:
      return "advanced";
    default:
      return {};
  }
}

}  // namespace lcos
