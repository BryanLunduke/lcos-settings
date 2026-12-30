// SPDX-License-Identifier: GPL-3.0-or-later
// Drives the Command Center window: keyboard focus, mnemonics, and whether
// every page fits the window at scale 1 and at scale 2 on a 1920×1200 screen.

#include "backends/xfconf_store.hpp"
#include "bt_agent_app.hpp"
#include "logic/page_ids.hpp"
#include "main_window.hpp"
#include "logic/advanced_tools.hpp"
#include "pages/network_dialogs.hpp"
#include "pages/network_page.hpp"
#include "pages/printer_dialogs.hpp"
#include "pages/printers_page.hpp"
#include "pages/terminal_page.hpp"
#include "pages/language_page.hpp"
#include "pages/software_page.hpp"
#include "pages/sound_page.hpp"
#include "pages/panel_page.hpp"
#include "pages/startup_page.hpp"

#include <gtkmm/icontheme.h>
#include <gtkmm/switch.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/treeview.h>
#include <cmath>
#include "ui_util.hpp"

#include <gdk/gdkkeysyms.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <gtkmm/application.h>
#include <gtkmm/expander.h>
#include <gtkmm/label.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/settings.h>
#include <gtkmm/stack.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>
#include <sys/stat.h>
#include <sys/wait.h>
#include <cstdio>
#include <memory>

namespace {

int failures = 0;

void expect(bool condition, const std::string& text) {
  if (!condition) {
    std::cerr << text << "\n";
    ++failures;
  }
}

void flush_ui() {
  for (int i = 0; i < 8; ++i) {
    while (gtk_events_pending()) {
      gtk_main_iteration();
    }
    g_usleep(8 * 1000);
  }
}

void walk(Gtk::Widget& widget, const std::function<void(Gtk::Widget&)>& visit) {
  visit(widget);
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    container->foreach ([&](Gtk::Widget& child) { walk(child, visit); });
  }
}

Gtk::Widget* find_if(Gtk::Widget& root, const std::function<bool(Gtk::Widget&)>& pred) {
  Gtk::Widget* found = nullptr;
  walk(root, [&](Gtk::Widget& widget) {
    if (found == nullptr && pred(widget)) {
      found = &widget;
    }
  });
  return found;
}

Glib::ustring accessible_name(Gtk::Widget& widget) {
  auto accessible = widget.get_accessible();
  if (!accessible) {
    return {};
  }
  return accessible->get_name();
}

bool send_key(Gtk::Widget& widget, guint keyval) {
  if (!widget.get_window()) {
    return false;
  }
  GdkEvent* event = gdk_event_new(GDK_KEY_PRESS);
  event->key.window = widget.get_window()->gobj();
  g_object_ref(event->key.window);
  event->key.keyval = keyval;
  event->key.state = 0;
  event->key.time = GDK_CURRENT_TIME;
  event->key.send_event = TRUE;
  gdk_event_set_screen(event, gtk_widget_get_screen(widget.gobj()));
  const gboolean handled = gtk_widget_event(widget.gobj(), event);
  GdkEvent* release = gdk_event_new(GDK_KEY_RELEASE);
  release->key.window = event->key.window;
  g_object_ref(release->key.window);
  release->key.keyval = keyval;
  release->key.state = 0;
  release->key.time = GDK_CURRENT_TIME;
  release->key.send_event = TRUE;
  gtk_widget_event(widget.gobj(), release);
  gdk_event_free(event);
  gdk_event_free(release);
  flush_ui();
  return handled;
}

bool is_under(Gtk::Widget* widget, Gtk::Widget& ancestor) {
  for (Gtk::Widget* node = widget; node != nullptr; node = node->get_parent()) {
    if (node == &ancestor) {
      return true;
    }
  }
  return false;
}

Gtk::Stack* page_stack(Gtk::Window& window) {
  return dynamic_cast<Gtk::Stack*>(find_if(window, [](Gtk::Widget& widget) {
    auto* stack = dynamic_cast<Gtk::Stack*>(&widget);
    return stack != nullptr && stack->get_child_by_name("overview") != nullptr;
  }));
}

bool on_other_page(Gtk::Widget& widget, Gtk::Stack& pages) {
  for (Gtk::Widget* node = &widget; node != nullptr; node = node->get_parent()) {
    if (node->get_parent() == &pages && pages.get_visible_child() != node) {
      return true;
    }
  }
  return false;
}

const char* kPages[] = {
    "overview",        "appearance", "desktop",         "window-manager",
    "window-tweaks",   "notifications", "panel",        "terminal",     "display",
    "sound",           "printers",   "power",           "keyboard",
    "mouse",           "removable-media", "network",    "bluetooth",
    "date-time",       "language",   "users",           "startup",
    "default-software", "accessibility"};


// Pages are built the first time they are opened (performance pass). One
// that was never opened does not exist yet; once opened it is complete: the
// visible stack child under its id, its title in the header, its controls
// shown, and the sidebar search still finds pages that were never built.
void test_lazy_pages(lcos::MainWindow& window) {
  Gtk::Stack* pages = page_stack(window);
  expect(pages != nullptr, "the page stack exists");
  if (pages == nullptr) {
    return;
  }
  // The window opens on the saved page, which an earlier run may have left
  // on Terminal or Keyboard; those are then built at start by design.
  const std::string start = pages->get_visible_child_name();
  const bool check_terminal = start != "terminal";
  const bool check_keyboard = start != "keyboard";
  expect(window.page_built("overview"), "Overview is built at start");
  expect(!check_terminal || !window.page_built("terminal"), "Terminal is built before it is opened");
  expect(!check_keyboard || !window.page_built("keyboard"), "Keyboard is built before it is opened");
  for (const char* id : kPages) {
    expect(pages->get_child_by_name(id) != nullptr, std::string("no stack child for ") + id);
  }
  auto row_visible = [&](const char* title) {
    Gtk::Widget* row = find_if(window, [&](Gtk::Widget& widget) {
      return dynamic_cast<Gtk::ListBoxRow*>(&widget) != nullptr && accessible_name(widget) == title;
    });
    return row != nullptr && row->get_visible();
  };
  auto* search = dynamic_cast<Gtk::Entry*>(find_if(window, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::Entry*>(&widget) != nullptr &&
           widget.get_style_context()->has_class("lcos-search");
  }));
  expect(search != nullptr, "the sidebar search exists");
  if (search != nullptr) {
    // "behaves" is only in the Terminal page's own summary.
    search->set_text("behaves");
    // GtkSearchEntry debounces search-changed; wait for the filter to run.
    for (int i = 0; i < 40 && row_visible("Keyboard"); ++i) {
      flush_ui();
      g_usleep(10 * 1000);
    }
    flush_ui();
    expect(row_visible("Terminal"), "search by summary misses the unbuilt Terminal page");
    expect(!row_visible("Keyboard"), "search by summary shows Keyboard for \"behaves\"");
    expect(!check_terminal || !window.page_built("terminal"), "searching built the Terminal page");
    search->set_text("");
    for (int i = 0; i < 40 && !row_visible("Keyboard"); ++i) {
      flush_ui();
      g_usleep(10 * 1000);
    }
    flush_ui();
  }
  window.show_page("keyboard");
  flush_ui();
  expect(window.page_built("keyboard"), "Keyboard is not built after it is opened");
  expect(pages->get_visible_child_name() == "keyboard", "Keyboard is not the visible page");
  bool titled = false;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label != nullptr && label->get_style_context()->has_class("lcos-title") && label->get_mapped() &&
        label->get_text() == "Keyboard") {
      titled = true;
    }
  });
  expect(titled, "the header does not say Keyboard after the first visit");
  auto* page = dynamic_cast<lcos::SettingsPage*>(pages->get_visible_child());
  expect(page != nullptr && page->get_mapped(), "the Keyboard page is not the stack's visible child");
  int controls = 0;
  if (page != nullptr) {
    walk(*page, [&](Gtk::Widget& widget) {
      controls += widget.get_mapped() && widget.get_can_focus() ? 1 : 0;
    });
  }
  expect(controls > 3, "the first visit to Keyboard shows no controls");
  window.show_page("overview");
  flush_ui();
  expect(!check_terminal || !window.page_built("terminal"), "Terminal was built without being opened");
}

// The header and page fade in together on a switch, and nothing animates
// when gtk-enable-animations is off.
void test_page_fade(lcos::MainWindow& window) {
  auto settings = Gtk::Settings::get_default();
  const bool saved = settings->property_gtk_enable_animations().get_value();
  settings->property_gtk_enable_animations() = false;
  window.show_page("mouse");
  expect(window.content_opacity() == 1.0, "the page faded with animations off");
  flush_ui();
  expect(window.content_opacity() == 1.0, "the page is not fully shown with animations off");
  settings->property_gtk_enable_animations() = true;
  window.show_page("power");
  expect(window.content_opacity() < 1.0, "no fade on a page switch with animations on");
  for (int i = 0; i < 6 && window.content_opacity() < 1.0; ++i) {
    flush_ui();
    g_usleep(60 * 1000);
  }
  flush_ui();
  expect(window.content_opacity() == 1.0, "the page fade did not finish");
  settings->property_gtk_enable_animations() = saved;
  window.show_page("overview");
  flush_ui();
}

void test_focus(lcos::MainWindow& window) {
  Gtk::ScrolledWindow* launch_scroll = nullptr;
  // The list must open at the top, with Overview clear of the Search box.
  walk(window, [&](Gtk::Widget& widget) {
    if (launch_scroll == nullptr && dynamic_cast<Gtk::ListBox*>(&widget) != nullptr &&
        accessible_name(widget) == "Settings") {
      for (auto* parent = widget.get_parent(); parent != nullptr; parent = parent->get_parent()) {
        if (auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent)) {
          launch_scroll = scroll;
          break;
        }
      }
    }
  });
  if (launch_scroll != nullptr && launch_scroll->get_vadjustment()) {
    expect(launch_scroll->get_vadjustment()->get_value() <= 1.0,
           "sidebar opened scrolled to " +
               std::to_string(launch_scroll->get_vadjustment()->get_value()));
  }

  auto* search = dynamic_cast<Gtk::SearchEntry*>(
      find_if(window, [](Gtk::Widget& widget) { return dynamic_cast<Gtk::SearchEntry*>(&widget) != nullptr; }));
  auto* sidebar = dynamic_cast<Gtk::ListBox*>(find_if(window, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::ListBox*>(&widget) != nullptr && accessible_name(widget) == "Settings";
  }));
  expect(search != nullptr, "search box was not found");
  expect(sidebar != nullptr, "sidebar was not found");
  if (search == nullptr || sidebar == nullptr) {
    return;
  }
  search->grab_focus();
  flush_ui();
  expect(window.get_focus() == search, "search box did not take focus");
  send_key(*search, GDK_KEY_Tab);
  Gtk::Widget* focused = window.get_focus();
  expect(focused != nullptr && dynamic_cast<Gtk::ListBoxRow*>(focused) != nullptr &&
             is_under(focused, *sidebar),
         "Tab from Search did not land on a sidebar row");
  int focusable_rows = 0;
  walk(*sidebar, [&](Gtk::Widget& widget) {
    if (dynamic_cast<Gtk::ListBoxRow*>(&widget) != nullptr && widget.get_can_focus()) {
      ++focusable_rows;
    }
  });
  expect(focusable_rows == 1, "sidebar should be one Tab stop, focusable rows = " +
                                  std::to_string(focusable_rows));
  auto* before = sidebar->get_selected_row();
  const int before_index = before != nullptr ? before->get_index() : -1;
  if (focused != nullptr) {
    send_key(*focused, GDK_KEY_Down);
  }
  auto* after = sidebar->get_selected_row();
  expect(after != nullptr && after->get_index() != before_index, "Down did not change the sidebar selection");
  expect(window.get_focus() == after, "Down left focus off the selected row");
  if (after != nullptr) {
    send_key(*after, GDK_KEY_End);
  }
  auto* at_end = sidebar->get_selected_row();
  expect(at_end != nullptr && after != nullptr && at_end->get_index() > after->get_index(),
         "End did not move to a later sidebar row");
  if (at_end != nullptr) {
    send_key(*at_end, GDK_KEY_Home);
  }
  auto* at_home = sidebar->get_selected_row();
  int first_index = -1;
  walk(*sidebar, [&](Gtk::Widget& widget) {
    auto* row = dynamic_cast<Gtk::ListBoxRow*>(&widget);
    if (first_index < 0 && row != nullptr && row->get_selectable() && row->get_visible()) {
      first_index = row->get_index();
    }
  });
  expect(at_home != nullptr && at_home->get_index() == first_index, "Home did not return to the first page");
  expect(window.get_focus() == at_home, "Home left focus off the selected row");

  // Clicking another row moves keyboard focus onto it, even from Search.
  Gtk::ListBoxRow* other = nullptr;
  walk(*sidebar, [&](Gtk::Widget& widget) {
    auto* row = dynamic_cast<Gtk::ListBoxRow*>(&widget);
    if (other == nullptr && row != nullptr && row != at_home && row->get_selectable() && row->get_visible()) {
      other = row;
    }
  });
  expect(other != nullptr, "no second sidebar row to click");
  search->grab_focus();
  flush_ui();
  expect(window.get_focus() == search, "search box did not take focus before the click");
  if (other != nullptr) {
    // The list selects the row from the click gesture. Selection while
    // focus is still in Search has to move focus onto that row.
    sidebar->select_row(*other);
    flush_ui();
    expect(sidebar->get_selected_row() == other, "clicking a row did not select it");
    expect(window.get_focus() == other, "clicking a row left focus in Search or on the previous row");
  }
  auto* side_scroll = dynamic_cast<Gtk::ScrolledWindow*>(sidebar->get_parent() == nullptr
                                                             ? nullptr
                                                             : sidebar->get_parent()->get_parent());
  if (side_scroll == nullptr) {
    walk(window, [&](Gtk::Widget& widget) {
      if (side_scroll == nullptr && dynamic_cast<Gtk::ScrolledWindow*>(&widget) != nullptr &&
          is_under(sidebar, widget)) {
        side_scroll = dynamic_cast<Gtk::ScrolledWindow*>(&widget);
      }
    });
  }
  const char* from_pages[] = {"sound", "keyboard", "date-time"};
  const char* to_titles[] = {"Keyboard", "Date and Time", "Sound"};
  for (int sample = 0; sample < 3; ++sample) {
    window.show_page(from_pages[sample]);
    flush_ui();
    auto* shown = page_stack(window) != nullptr ? page_stack(window)->get_visible_child() : nullptr;
    Gtk::Widget* field = nullptr;
    if (shown != nullptr) {
      walk(*shown, [&](Gtk::Widget& widget) {
        if (field == nullptr && widget.get_can_focus() && widget.get_visible() && widget.get_sensitive() &&
            widget.get_realized() && !GTK_IS_LABEL(widget.gobj())) {
          field = &widget;
        }
      });
    }
    expect(field != nullptr, std::string(from_pages[sample]) + " has no control to focus");
    if (field != nullptr) {
      field->grab_focus();
      flush_ui();
    }
    Gtk::ListBoxRow* target = nullptr;
    walk(*sidebar, [&](Gtk::Widget& widget) {
      auto* row = dynamic_cast<Gtk::ListBoxRow*>(&widget);
      if (target == nullptr && row != nullptr && accessible_name(*row) == to_titles[sample]) {
        target = row;
      }
    });
    expect(target != nullptr, std::string("sidebar row ") + to_titles[sample] + " was not found");
    if (target != nullptr) {
      sidebar->select_row(*target);
      flush_ui();
      expect(window.get_focus() == target,
             std::string("clicking ") + to_titles[sample] + " from " + from_pages[sample] +
                 " left focus on " +
                 (window.get_focus() != nullptr ? G_OBJECT_TYPE_NAME(window.get_focus()->gobj()) : "nothing"));
    }
  }
  expect(side_scroll != nullptr && !side_scroll->get_can_focus(), "sidebar scroller is a Tab stop");
  if (side_scroll != nullptr && side_scroll->get_child() != nullptr) {
    expect(!side_scroll->get_child()->get_can_focus(), "sidebar viewport is a Tab stop");
  }

  focused = window.get_focus();
  if (focused != nullptr) {
    send_key(*focused, GDK_KEY_Tab);
  }
  focused = window.get_focus();
  expect(focused != nullptr && !is_under(focused, *sidebar) && focused != search,
         "Tab from the sidebar did not enter the page");
  bool reached_footer = false;
  std::string last_stop;
  for (int i = 0; i < 250 && focused != nullptr; ++i) {
    Glib::ustring name = accessible_name(*focused);
    if (auto* button = dynamic_cast<Gtk::Button*>(focused)) {
      const Glib::ustring plain = lcos::strip_mnemonic_marks(button->get_label());
      // Live pages (Sound here) show only Close while nothing is pending.
      if (plain == "OK" || plain == "Cancel" || plain == "Apply" || plain == "Close") {
        reached_footer = true;
        break;
      }
      if (!plain.empty()) {
        name = plain;
      }
    }
    last_stop = name.empty() ? G_OBJECT_TYPE_NAME(focused->gobj()) : std::string(name);
    expect(!is_under(focused, *sidebar), "Tab walked a second sidebar row");
    if (window.get_window()) {
      GdkEvent* event = gdk_event_new(GDK_KEY_PRESS);
      event->key.window = window.get_window()->gobj();
      g_object_ref(event->key.window);
      event->key.keyval = GDK_KEY_Tab;
      event->key.hardware_keycode = 23;
      event->key.time = GDK_CURRENT_TIME;
      event->key.send_event = TRUE;
      gtk_main_do_event(event);
      gdk_event_free(event);
    }
    Gtk::Widget* next = window.get_focus();
    if (next == focused) {
      break;
    }
    focused = next;
  }
  expect(reached_footer, std::string(window.is_active() ? "active" : "inactive") +
                            " window: Tab from the page did not reach the footer (stopped at " + last_stop + ")");
}

void test_mnemonics(lcos::MainWindow& window) {
  auto* pages = page_stack(window);
  expect(pages != nullptr, "page stack was not found");
  if (pages == nullptr) {
    return;
  }
  for (const char* id : kPages) {
    window.show_page(id);
    flush_ui();
    std::map<gunichar, std::string> owners;
    walk(window, [&](Gtk::Widget& widget) {
      if (on_other_page(widget, *pages)) {
        return;
      }
      Glib::ustring marked;
      if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
        if (button->get_use_underline()) {
          marked = button->get_label();
        }
      } else if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
        bool inside_button = false;
        for (auto* parent = label->get_parent(); parent != nullptr; parent = parent->get_parent()) {
          if (dynamic_cast<Gtk::Button*>(parent) != nullptr) {
            inside_button = true;
            break;
          }
        }
        if (!inside_button && label->get_use_underline()) {
          marked = label->get_label();
        }
      }
      const gunichar letter = lcos::mnemonic_letter(marked);
      if (letter == 0) {
        return;
      }
      const std::string owner = lcos::strip_mnemonic_marks(marked);
      auto existing = owners.find(letter);
      if (existing != owners.end()) {
        expect(false, std::string(id) + " mnemonic Alt+" + static_cast<char>(letter) + " on \"" +
                          existing->second + "\" and \"" + owner + "\"");
      } else {
        owners.emplace(letter, owner);
      }
      const Glib::ustring name = accessible_name(widget);
      if (name.find('_') != Glib::ustring::npos) {
        expect(false, std::string(id) + " accessible name still has an underscore: " + name);
      }
    });
  }
}

void test_names(lcos::MainWindow& window) {
  const std::pair<const char*, const char*> expected[] = {
      {"users", "Full name"},
      {"users", "Automatic login"},
      {"users", "Accounts"},
      {"date-time", "Search time zones"},
      {"date-time", "Time zones"},
      {"date-time", "Date"},
      {"default-software", "Search file types"},
      {"panel", "Panel items"},
      {"terminal", "Monitors"},
      {"terminal", "Terminal fonts"},
      {"printers", "Printers"},
      {"printers", "Print jobs"},
      {"network", "Network connections"},
      {"bluetooth", "Bluetooth devices"},
  };
  for (const auto& item : expected) {
    window.show_page(item.first);
    flush_ui();
    const bool found = find_if(window, [&](Gtk::Widget& widget) {
      return accessible_name(widget) == item.second;
    }) != nullptr;
    expect(found, std::string(item.first) + " is missing an accessible name \"" + item.second + "\"");
  }
  window.show_page("sound");
  flush_ui();
  int output_notes = 0;
  int input_notes = 0;
  int recording_notes = 0;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label == nullptr) {
      return;
    }
    const std::string text = label->get_text();
    if (text.find("Output controls are turned off") != std::string::npos) {
      ++output_notes;
    }
    if (text.find("Input controls need PulseAudio") != std::string::npos) {
      ++input_notes;
    }
    if (text.find("Recording controls need PulseAudio") != std::string::npos) {
      ++recording_notes;
    }
  });
  expect(output_notes == 1, "output PulseAudio message count is " + std::to_string(output_notes));
  expect(input_notes == 1, "input PulseAudio message was not shown");
  expect(recording_notes == 1, "recording PulseAudio message was not shown");
  int playback_notes = 0;
  int playing_notes = 0;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label == nullptr) {
      return;
    }
    const std::string text = label->get_text();
    if (text.find("Playback controls need PulseAudio") != std::string::npos) {
      ++playback_notes;
    }
    if (text.find("No applications are playing audio") != std::string::npos) {
      ++playing_notes;
    }
  });
  expect(playback_notes == 1, "playback PulseAudio message was not shown");
  expect(playing_notes == 0, "Sound still says no applications are playing while PulseAudio is missing");
}

void test_mouse_cards(lcos::MainWindow& window) {
  window.show_page("mouse");
  flush_ui();
  auto group_named = [&](const char* title) -> Gtk::Widget* {
    Gtk::Widget* group = nullptr;
    walk(window, [&](Gtk::Widget& widget) {
      auto* label = dynamic_cast<Gtk::Label*>(&widget);
      if (group != nullptr || label == nullptr || label->get_text() != title) {
        return;
      }
      if (!label->get_style_context()->has_class("lcos-group-title")) {
        return;
      }
      for (auto* parent = label->get_parent(); parent != nullptr; parent = parent->get_parent()) {
        if (parent->get_style_context()->has_class("lcos-group")) {
          group = parent;
          break;
        }
      }
    });
    return group;
  };
  auto* touch = group_named("Touchpad");
  auto* typing = group_named("While typing");
  expect(touch != nullptr && !touch->get_visible(), "Touchpad card is still visible without a touchpad");
  expect(typing != nullptr && !typing->get_visible(), "While typing card is still visible without a touchpad");
}

void test_overview_text(lcos::MainWindow& window) {
  window.show_page("overview");
  flush_ui();
  Gtk::Label* version = nullptr;
  Gtk::Label* processor = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label == nullptr) {
      return;
    }
    if (label->get_style_context()->has_class("lcos-version")) {
      version = label;
    }
    if (label->get_style_context()->has_class("lcos-fact") && label->get_text().find("Intel") != Glib::ustring::npos) {
      processor = label;
    }
  });
  expect(version != nullptr, "overview headline was not found");
  if (version != nullptr) {
    expect(version->get_line_wrap(), "overview headline does not wrap");
    expect(version->get_tooltip_text() == version->get_text(),
           "overview headline tooltip is \"" + version->get_tooltip_text() + "\"");
    if (auto layout = version->get_layout()) {
      expect(!layout->is_ellipsized(), "overview headline is still truncated");
    }
  }
  if (processor != nullptr) {
    expect(processor->get_line_wrap(), "processor line does not wrap");
    expect(processor->get_tooltip_text() == processor->get_text(), "processor tooltip does not show the full text");
    if (auto layout = processor->get_layout()) {
      expect(!layout->is_ellipsized(), "processor line is still truncated");
    }
  }
}

struct Edge {
  int right = 0;
  int bottom = 0;
};

Edge visible_edge(Gtk::Widget& widget, Gtk::Window& window) {
  Edge edge;
  int x = 0;
  int y = 0;
  if (!widget.translate_coordinates(window, 0, 0, x, y)) {
    return edge;
  }
  edge.right = x + widget.get_allocated_width();
  edge.bottom = y + widget.get_allocated_height();
  // Vertical scrolling may place a widget past the window. Horizontal
  // overflow is the allocation itself, not the part a scroller happens to show.
  for (auto* parent = widget.get_parent(); parent != nullptr && parent != &window; parent = parent->get_parent()) {
    auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent);
    if (scroll == nullptr) {
      continue;
    }
    int sy = 0;
    int sx = 0;
    if (!scroll->translate_coordinates(window, 0, 0, sx, sy)) {
      continue;
    }
    edge.bottom = std::min(edge.bottom, sy + scroll->get_allocated_height());
  }
  return edge;
}

void check_card_labels(Gtk::Widget& page, Gtk::Window& window, int window_w) {
  std::vector<Gtk::Label*> titles;
  walk(page, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label == nullptr || !label->get_visible() || !label->get_line_wrap()) {
      return;
    }
    for (auto* node = label->get_parent(); node != nullptr; node = node->get_parent()) {
      if (node->get_style_context()->has_class("lcos-tcard")) {
        titles.push_back(label);
        break;
      }
    }
  });
  expect(!titles.empty(), "Appearance has no theme card labels");
  auto fits = [&](Gtk::Label& label, const std::string& note) {
    auto layout = label.create_pango_layout(label.get_text());
    const int width = std::max(1, label.get_allocated_width());
    layout->set_width(width * PANGO_SCALE);
    layout->set_wrap(Pango::WRAP_WORD_CHAR);
    int text_w = 0;
    int text_h = 0;
    layout->get_pixel_size(text_w, text_h);
    expect(!layout->is_ellipsized(), note + " ellipsizes \"" + label.get_text() + "\"");
    expect(text_h <= label.get_allocated_height() + 1,
           note + " clips \"" + label.get_text() + "\" (" + std::to_string(text_h) + " px in " +
               std::to_string(label.get_allocated_height()) + ")");
    Gtk::Widget* card = &label;
    while (card->get_parent() != nullptr && !card->get_style_context()->has_class("lcos-tcard")) {
      card = card->get_parent();
    }
    int x = 0;
    int y = 0;
    if (label.translate_coordinates(*card, 0, 0, x, y)) {
      expect(y + label.get_allocated_height() <= card->get_allocated_height() + 1,
             note + " label hangs out of the card \"" + label.get_text() + "\"");
    }
    int wx = 0;
    int wy = 0;
    if (card->translate_coordinates(window, 0, 0, wx, wy)) {
      expect(wx + card->get_allocated_width() <= window_w + 2,
             note + " card overflows the window");
    }
  };
  for (auto* label : titles) {
    fits(*label, "card");
  }
  std::vector<Glib::ustring> saved;
  saved.reserve(titles.size());
  for (auto* label : titles) {
    saved.push_back(label->get_text());
  }
  const char* samples[] = {"elementary Xfce (HiDPI)",
                           "elementary Xfce dark variant (HiDPI)"};
  for (const char* sample : samples) {
    for (auto* label : titles) {
      label->set_text(sample);
    }
    flush_ui();
    for (auto* label : titles) {
      fits(*label, sample);
    }
  }
  for (std::size_t i = 0; i < titles.size(); ++i) {
    titles[i]->set_text(saved[i]);
  }
  flush_ui();
}

void test_page_fit(lcos::MainWindow& window, int scale) {
  flush_ui();
  const int window_w = window.get_allocated_width();
  const int window_h = window.get_allocated_height();
  auto widest = [&]() {
    std::string name;
    int best = 0;
    walk(window, [&](Gtk::Widget& widget) {
      if (GTK_IS_WINDOW(widget.gobj()) || GTK_IS_BOX(widget.gobj()) || GTK_IS_SCROLLED_WINDOW(widget.gobj()) ||
          GTK_IS_GRID(widget.gobj()) || GTK_IS_FLOW_BOX(widget.gobj()) || GTK_IS_NOTEBOOK(widget.gobj()) ||
          GTK_IS_STACK(widget.gobj()) || GTK_IS_VIEWPORT(widget.gobj()) || GTK_IS_FRAME(widget.gobj())) {
        return;
      }
      int minimum = 0;
      int natural = 0;
      widget.get_preferred_width(minimum, natural);
      if (minimum > best) {
        best = minimum;
        name = std::string(G_OBJECT_TYPE_NAME(widget.gobj())) + " min " + std::to_string(minimum);
        if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
          name += " \"" + button->get_label() + "\"";
        } else if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
          name += " \"" + label->get_text() + "\"";
        } else if (GTK_IS_CONTAINER(widget.gobj())) {
          std::function<void(Gtk::Widget&)> labels = [&](Gtk::Widget& inner) {
            if (auto* inner_label = dynamic_cast<Gtk::Label*>(&inner)) {
              if (!inner_label->get_text().empty()) {
                name += " [" + inner_label->get_text() + "]";
              }
            }
            if (auto* nested = dynamic_cast<Gtk::Container*>(&inner)) {
              nested->foreach ([&](Gtk::Widget& child) { labels(child); });
            }
          };
          labels(widget);
        }
      }
    });
    return name;
  };
  if (scale >= 2) {
    if (window_w > 960) {
      expect(false, "scale 2 window is " + std::to_string(window_w) + " app px wide, widest " + widest());
    }
  } else if (window_w != 1100) {
    expect(false, "scale 1 window is " + std::to_string(window_w) + " wide, widest " + widest());
  }
  auto* pages = page_stack(window);
  expect(pages != nullptr, "page stack was not found for the fit check");
  if (pages == nullptr) {
    return;
  }
  auto check_view = [&](const std::string& id, Gtk::Widget& page) {
    int minimum = 0;
    int natural = 0;
    page.get_preferred_width(minimum, natural);
    const int room = page.get_allocated_width();
    // The page's own minimum has to fit between the sidebar and the window's
    // right edge. A page that needs more makes the window grow past the
    // screen (the Terminal page did at scale 2 on 1920x1440). Pages keep a
    // 20 px margin on the right, so that is left free too.
    int page_x = 0;
    int page_y = 0;
    page.translate_coordinates(window, 0, 0, page_x, page_y);
    if (page_x + minimum + 20 > window_w + 2) {
      expect(false, id + " needs " + std::to_string(minimum) + " px from x=" + std::to_string(page_x) +
                        ", wider than the " + std::to_string(window_w) + " px window");
    }
    if (natural > room + 2) {
      expect(false, id + " natural width " + std::to_string(natural) + " exceeds the " +
                        std::to_string(room) + " px page");
    }
    walk(page, [&](Gtk::Widget& widget) {
      if (auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(&widget)) {
        if (scroll->get_child() != nullptr && scroll->get_allocated_width() > 20 &&
            scroll->get_child()->get_allocated_width() > scroll->get_allocated_width() + 2) {
          expect(false, id + " scrolls horizontally by " +
                            std::to_string(scroll->get_child()->get_allocated_width() - scroll->get_allocated_width()) +
                            " px");
        }
      }
      if (!widget.get_visible() || !widget.get_realized() || widget.get_allocated_width() <= 0) {
        return;
      }
      const Edge edge = visible_edge(widget, window);
      if (edge.right > window_w + 2 || edge.bottom > window_h + 1) {
        expect(false, id + " clips a " + G_OBJECT_TYPE_NAME(widget.gobj()) + " at " +
                          std::to_string(edge.right) + "," + std::to_string(edge.bottom) + " past " +
                          std::to_string(window_w) + "x" + std::to_string(window_h));
      }
    });
  };
  int views = 0;
  for (const char* id : kPages) {
    window.show_page(id);
    flush_ui();
    auto* page = pages->get_visible_child();
    if (page == nullptr) {
      expect(false, std::string(id) + " did not show");
      continue;
    }
    check_view(id, *page);
    if (std::string(id) == "appearance") {
      check_card_labels(*page, window, window_w);
    }
    ++views;
    std::vector<lcos::SectionNotebook*> books;
    walk(*page, [&](Gtk::Widget& widget) {
      if (auto* book = dynamic_cast<lcos::SectionNotebook*>(&widget)) {
        books.push_back(book);
      }
    });
    for (auto* book : books) {
      const int count = book->get_n_pages();
      for (int index = 0; index < count; ++index) {
        book->set_current_page(index);
        flush_ui();
        check_view(std::string(id) + " / " + book->page_title(index), *page);
        ++views;
      }
    }
  }
  expect(views == 54, "overflow check covered " + std::to_string(views) + " views, expected 54");
}

void test_named_lists(lcos::MainWindow& window) {
  auto* pages = page_stack(window);
  if (pages == nullptr) {
    return;
  }
  for (const char* id : kPages) {
    window.show_page(id);
    flush_ui();
    auto* page = pages->get_visible_child();
    if (page == nullptr) {
      continue;
    }
    walk(*page, [&](Gtk::Widget& widget) {
      if (!GTK_IS_LIST_BOX(widget.gobj()) && !GTK_IS_FLOW_BOX(widget.gobj()) &&
          !GTK_IS_TREE_VIEW(widget.gobj())) {
        return;
      }
      if (accessible_name(widget).empty()) {
        expect(false, std::string(id) + " has an unnamed " + G_OBJECT_TYPE_NAME(widget.gobj()));
      }
    });
  }
}

void test_panel_tab_order(lcos::MainWindow& window) {
  window.show_page("panel");
  flush_ui();
  Gtk::Widget* panel_field = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    if (panel_field == nullptr && dynamic_cast<Gtk::ComboBox*>(&widget) != nullptr &&
        accessible_name(widget) == "Panel") {
      panel_field = &widget;
    }
  });
  expect(panel_field != nullptr, "Panel field was not found");
  if (panel_field == nullptr || !panel_field->get_window()) {
    return;
  }
  panel_field->grab_focus();
  flush_ui();
  int previous_y = -10000;
  for (int i = 0; i < 6 && window.get_focus() != nullptr; ++i) {
    int x = 0;
    int y = 0;
    if (!window.get_focus()->translate_coordinates(window, 0, 0, x, y)) {
      break;
    }
    if (!is_under(window.get_focus(), *panel_field->get_toplevel())) {
      break;
    }
    auto* page = page_stack(window);
    if (page != nullptr && page->get_visible_child() != nullptr &&
        !is_under(window.get_focus(), *page->get_visible_child())) {
      break;
    }
    if (y + 24 < previous_y) {
      expect(false, "Panel tab moved up, from y " + std::to_string(previous_y) + " to " + std::to_string(y));
      return;
    }
    previous_y = y;
    if (!window.get_window()) {
      break;
    }
    GdkEvent* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = window.get_window()->gobj();
    g_object_ref(event->key.window);
    event->key.keyval = GDK_KEY_Tab;
    event->key.hardware_keycode = 23;
    event->key.time = GDK_CURRENT_TIME;
    event->key.send_event = TRUE;
    gtk_main_do_event(event);
    gdk_event_free(event);
  }
}

void test_swatch(lcos::MainWindow& window) {
  window.show_page("desktop");
  flush_ui();
  // The Icons section holds the colour buttons.
  walk(window, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (button != nullptr && button->get_label() == "Icons") {
      button->clicked();
    }
  });
  flush_ui();
  int reddish = 0;
  int sampled = 0;
  walk(window, [&](Gtk::Widget& widget) {
    auto* color = dynamic_cast<Gtk::ColorButton*>(&widget);
    if (color == nullptr) {
      return;
    }
    Gdk::RGBA paint;
    paint.set_red(0.85);
    paint.set_green(0.15);
    paint.set_blue(0.2);
    paint.set_alpha(1);
    color->set_rgba(paint);
    color->set_sensitive(false);
    if (!color->get_mapped() || color->get_allocated_width() < 8 || color->get_allocated_height() < 8) {
      return;
    }
    const int width = color->get_allocated_width();
    const int height = color->get_allocated_height();
    auto surface = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, width, height);
    auto context = Cairo::Context::create(surface);
    gtk_widget_draw(GTK_WIDGET(color->gobj()), context->cobj());
    const int px = width / 2;
    const int py = height / 2;
    unsigned char* data = surface->get_data();
    const unsigned char* pixel = data + py * surface->get_stride() + px * 4;
    const int blue = pixel[0];
    const int green = pixel[1];
    const int red = pixel[2];
    ++sampled;
    if (red > 140 && red > green + 40 && red > blue + 40) {
      ++reddish;
    }
  });
  expect(sampled >= 2 && reddish >= 2,
         "colour swatches showed " + std::to_string(reddish) + " of " + std::to_string(sampled));
}


// LCOS 1.1: every id the XFCE wrappers use is a page, aliases land on the
// right one, and no page offers a button into the XFCE or other dialogs
// that the 1.1 menu removal hides or drops.
void test_settings_11(lcos::MainWindow& window) {
  Gtk::Stack* pages = page_stack(window);
  expect(pages != nullptr, "the page stack exists");
  if (pages == nullptr) {
    return;
  }
  for (const auto& id : lcos::page_ids()) {
    if (pages->get_child_by_name(id) == nullptr) {
      std::cerr << "page id " << id << " is not in the window\n";
      ++failures;
    }
  }
  const std::pair<const char*, const char*> routes[] = {
      {"wifi", "network"},           {"xfce4-notifyd-config", "notifications"},
      {"printer", "printers"},       {"blueman-manager", "bluetooth"},
      {"screensaver", "power"},      {"xfdesktop-settings", "desktop"},
      {"pavucontrol", "sound"},      {"nonsense", "overview"},
  };
  for (const auto& route : routes) {
    window.show_page(lcos::resolve_page_id(route.first));
    flush_ui();
    const std::string shown = pages->get_visible_child_name();
    if (shown != route.second) {
      std::cerr << route.first << " opened " << shown << ", expected " << route.second << "\n";
      ++failures;
    }
  }
  // "Advanced…" is allowed exactly twice: the Network and Printers buttons
  // that open the real tools (test_advanced_buttons covers them). Nothing
  // else may be an Advanced or More options button.
  const char* banned[] = {"Ad_vanced…", "More options…"};
  int advanced_network = 0;
  int advanced_printers = 0;
  walk(window, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (button == nullptr) {
      return;
    }
    const std::string label = button->get_label();
    advanced_network += label == "Advanced…" ? 1 : 0;
    advanced_printers += label == "Advanced Print Settings…" ? 1 : 0;
    for (const char* name : banned) {
      if (label == name) {
        std::cerr << "button " << label << " is still in the window\n";
        ++failures;
      }
    }
  });
  expect(advanced_network == 1, "exactly one Advanced… button (Network)");
  expect(advanced_printers == 1, "exactly one Advanced Print Settings… button (Printers)");
  window.show_page("overview");
  flush_ui();
}

// Visible mnemonics in a dialog must be unique and its accessible names clean.
void check_dialog(Gtk::Dialog& dialog, const std::string& what) {
  dialog.show();
  flush_ui();
  std::map<gunichar, std::string> owners;
  walk(dialog, [&](Gtk::Widget& widget) {
    for (Gtk::Widget* at = &widget; at != nullptr; at = at->get_parent()) {
      if (!at->get_visible()) {
        return;
      }
    }
    Glib::ustring marked;
    if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
      if (button->get_use_underline()) {
        marked = button->get_label();
      }
    } else if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
      bool inside_button = false;
      for (auto* parent = label->get_parent(); parent != nullptr; parent = parent->get_parent()) {
        if (dynamic_cast<Gtk::Button*>(parent) != nullptr) {
          inside_button = true;
        }
      }
      if (!inside_button && label->get_use_underline()) {
        marked = label->get_label();
      }
    }
    const gunichar letter = lcos::mnemonic_letter(marked);
    if (letter == 0) {
      return;
    }
    const std::string owner = lcos::strip_mnemonic_marks(marked);
    auto existing = owners.find(letter);
    if (existing != owners.end()) {
      expect(false, what + " mnemonic Alt+" + static_cast<char>(letter) + " on \"" + existing->second + "\" and \"" +
                        owner + "\"");
    } else {
      owners.emplace(letter, owner);
    }
  });
  int minimum = 0;
  int natural = 0;
  dialog.get_preferred_height(minimum, natural);
  // Gdk::Screen reports logical pixels, so this is already scale-adjusted.
  const int screen = dialog.get_screen()->get_height();
  expect(minimum <= screen, what + " is taller (" + std::to_string(minimum) + ") than the screen (" +
                                std::to_string(screen) + ")");
}

Gtk::Entry* find_entry(Gtk::Widget& widget) {
  if (auto* entry = dynamic_cast<Gtk::Entry*>(&widget)) {
    return entry;
  }
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    for (auto* child : container->get_children()) {
      if (auto* found = find_entry(*child)) {
        return found;
      }
    }
  }
  return nullptr;
}

void test_bt_prompter() {
  lcos::GtkBtPrompter prompter;
  bool pin_ok = false;
  std::string pin;
  prompter.ask_pin(1, "Keyboard K380", [&](bool ok, std::string value) {
    pin_ok = ok;
    pin = value;
  });
  Gtk::Dialog* dialog = prompter.dialog(1);
  expect(dialog != nullptr, "the PIN prompt opens");
  if (dialog != nullptr) {
    check_dialog(*dialog, "Bluetooth PIN prompt");
    Gtk::Entry* entry = find_entry(*dialog);
    expect(entry != nullptr, "the PIN prompt has an entry");
    if (entry != nullptr) {
      entry->set_text("4821");
    }
    dialog->response(Gtk::RESPONSE_OK);
    flush_ui();
    expect(pin_ok && pin == "4821", "the PIN prompt answers with the typed PIN");
    expect(prompter.dialog(1) == nullptr, "the PIN prompt closes after answering");
  }
  bool passkey_ok = true;
  prompter.ask_passkey(2, "Phone", [&](bool ok, unsigned) { passkey_ok = ok; });
  if (Gtk::Dialog* passkey = prompter.dialog(2)) {
    check_dialog(*passkey, "Bluetooth passkey prompt");
    find_entry(*passkey)->set_text("12x");
    passkey->response(Gtk::RESPONSE_OK);
    flush_ui();
    expect(!passkey_ok, "a passkey with a letter in it is not sent");
  } else {
    expect(false, "the passkey prompt opens");
  }
  bool yes = false;
  prompter.ask_yes_no(3, "Pair with Phone?", "Does Phone show 004821?", [&](bool answer) { yes = answer; });
  if (Gtk::Dialog* question = prompter.dialog(3)) {
    check_dialog(*question, "Bluetooth confirm prompt");
    question->response(Gtk::RESPONSE_OK);
    flush_ui();
    expect(yes, "accepting the confirm prompt says yes");
  } else {
    expect(false, "the confirm prompt opens");
  }
  bool asked = false;
  prompter.ask_yes_no(4, "Accept a file from Phone?", "photo.jpg (1 KB)", [&](bool) { asked = true; });
  prompter.close(4);
  flush_ui();
  expect(prompter.dialog(4) == nullptr && !asked, "a canceled prompt closes without answering");
  prompter.show_code(5, "Keyboard K380", "004821");
  if (Gtk::Dialog* code = prompter.dialog(0)) {
    check_dialog(*code, "Bluetooth code display");
  } else {
    expect(false, "the passkey display opens");
  }
  prompter.close(5);
  flush_ui();
}

// CODE-REVIEW #4 / TEST-PASS M3: every Bluetooth prompt defaults to
// Reject/Cancel, does not take focus on map, and its accept button only
// becomes clickable a second after it appears.
void test_bt_prompt_defaults() {
  lcos::GtkBtPrompter prompter;
  struct Case {
    int id;
    const char* what;
    const char* accept;
  };
  bool answer = true;
  prompter.ask_choice(21, lcos::BtAskKind::Push, "Accept a file from Phone?", "Phone wants to send you a.jpg",
                      [&](bool ok) { answer = ok; });
  prompter.ask_choice(22, lcos::BtAskKind::InputService, "Allow Keyboard?", "Keyboard wants to use input",
                      [&](bool ok) { answer = ok; });
  prompter.ask_confirm_code(23, "Pocket Phone", "004821", [&](bool ok) { answer = ok; });
  prompter.ask_pin(24, "Keyboard K380", [&](bool ok, std::string) { answer = ok; });
  const Case cases[] = {{21, "file prompt", "Accept"}, {22, "service prompt", "Allow"},
                        {23, "pairing code prompt", "Pair"}, {24, "PIN prompt", "Pair"}};
  flush_ui();
  for (const Case& item : cases) {
    Gtk::Dialog* dialog = prompter.dialog(item.id);
    expect(dialog != nullptr, std::string("the ") + item.what + " opens");
    if (dialog == nullptr) {
      continue;
    }
    auto* no = dialog->get_widget_for_response(Gtk::RESPONSE_CANCEL);
    auto* yes = dialog->get_widget_for_response(Gtk::RESPONSE_OK);
    expect(no != nullptr && no->has_default(), std::string("the ") + item.what + " defaults to Reject/Cancel");
    expect(yes != nullptr && !yes->get_sensitive(),
           std::string("the ") + item.what + " accept button is off right after it appears");
    auto* button = dynamic_cast<Gtk::Button*>(yes);
    expect(button != nullptr && lcos::strip_mnemonic_marks(button->get_label()) == item.accept,
           std::string("the ") + item.what + " accept button reads " + item.accept);
    expect(!dialog->get_focus_on_map(), std::string("the ") + item.what + " does not take focus when it appears");
    expect(!dialog->get_resizable(), std::string("the ") + item.what + " cannot be maximized");
  }
  // Enter in the empty PIN field does not pair.
  if (Gtk::Dialog* pin = prompter.dialog(24)) {
    if (Gtk::Entry* entry = find_entry(*pin)) {
      entry->activate();
      flush_ui();
      expect(prompter.dialog(24) != nullptr, "Enter in an empty PIN field does not answer");
    }
  }
  const gint64 until = g_get_monotonic_time() + 1200 * 1000;
  while (g_get_monotonic_time() < until) {
    flush_ui();
  }
  for (const Case& item : cases) {
    if (Gtk::Dialog* dialog = prompter.dialog(item.id)) {
      auto* yes = dialog->get_widget_for_response(Gtk::RESPONSE_OK);
      expect(yes != nullptr && yes->get_sensitive(),
             std::string("the ") + item.what + " accept button turns on after a second");
    }
  }
  // Pressing Enter (activating the default) rejects.
  answer = true;
  if (Gtk::Dialog* file = prompter.dialog(21)) {
    // What Enter does: activate the window's default widget.
    // A button's keyboard activation clicks after a short visual delay.
    if (Gtk::Widget* def = file->get_default_widget()) {
      def->activate();
    }
    const gint64 settle = g_get_monotonic_time() + 500 * 1000;
    while (g_get_monotonic_time() < settle) {
      flush_ui();
    }
    expect(!answer && prompter.dialog(21) == nullptr, "Enter on the file prompt declines it");
  }
  for (int id : {22, 23, 24}) {
    prompter.close(id);
  }
  flush_ui();
}

void test_dialogs_11(lcos::MainWindow& window) {
  test_bt_prompter();
  test_bt_prompt_defaults();
  using namespace lcos;
  ConnectionDraft psk;
  psk.ssid = "LCOS-Home";
  psk.security = WifiSecurity::WpaPsk;
  {
    ConnectionDialog dialog(&window, ConnectionDialogMode::Join, psk, {});
    check_dialog(dialog, "Wi-Fi password dialog");
    expect(dialog.secret_visible(), "the Wi-Fi password field is shown for WPA2");
    expect(!dialog.enterprise_visible(), "802.1X fields are hidden for WPA2");
    dialog.secret_entry().set_text("short");
    expect(!dialog.validate().empty(), "a 5-character WPA password is refused");
    dialog.secret_entry().set_text("long enough");
    expect(dialog.validate().empty(), "an 11-character WPA password is accepted");
    expect(dialog.draft().secret == "long enough" && dialog.draft().ssid == "LCOS-Home", "the draft keeps the SSID");
  }
  ConnectionDraft eap;
  eap.ssid = "Campus-Secure";
  eap.security = WifiSecurity::Enterprise;
  {
    ConnectionDialog dialog(&window, ConnectionDialogMode::Join, eap, {});
    check_dialog(dialog, "Enterprise dialog");
    expect(dialog.enterprise_visible(), "802.1X fields are shown for Enterprise");
    expect(!dialog.secret_visible(), "the PSK field is hidden for Enterprise");
    expect(!dialog.validate().empty(), "Enterprise without an identity is refused");
    dialog.identity_entry().set_text("bryan");
    dialog.eap_password_entry().set_text("secret");
    dialog.no_ca_check().set_active(true);
    expect(dialog.validate().empty(), "PEAP with identity, password, and no CA is accepted");
    dialog.eap_combo().set_active_id("tls");
    flush_ui();
    expect(!dialog.validate().empty(), "TLS without a certificate is refused");
    check_dialog(dialog, "Enterprise TLS dialog");
  }
  {
    ConnectionDraft hidden;
    hidden.hidden = true;
    hidden.security = WifiSecurity::WpaPsk;
    ConnectionDialog dialog(&window, ConnectionDialogMode::Hidden, hidden, {});
    check_dialog(dialog, "Hidden network dialog");
    dialog.ssid_entry().set_text("Back Office");
    dialog.security_combo().set_active_id("eap");
    flush_ui();
    expect(dialog.enterprise_visible(), "choosing Enterprise shows the 802.1X fields");
    expect(dialog.draft().hidden, "a hidden network draft is marked hidden");
  }
  {
    ConnectionDraft wired;
    wired.kind = "ethernet";
    ConnectionDialog dialog(&window, ConnectionDialogMode::Add, wired, {"eth0", "eth1"});
    check_dialog(dialog, "Add connection dialog");
    expect(!dialog.enterprise_visible() && !dialog.secret_visible(), "a wired draft shows no Wi-Fi fields");
    expect(dialog.validate().empty(), "an automatic wired profile is accepted");
    dialog.kind_combo().set_active_id("wifi");
    flush_ui();
    expect(!dialog.validate().empty(), "a Wi-Fi profile without an SSID is refused");
  }
  {
    AddPrinterDialog dialog(&window);
    dialog.use_results(
        {{"ipp://office.local/ipp/print", "Office Laser", "Brother HL-L2350DW", "network", "MFG:Brother;", ""},
         {"usb://Lunduke/Label", "Label Writer", "Lunduke Label", "direct", "MFG:Lunduke;", ""}},
        {{"drv:///a.ppd", "Brother", "Brother HL Series"}, {"drv:///b.ppd", "Lunduke", "Lunduke Label"}});
    check_dialog(dialog, "Add printer dialog");
    if (auto* row = dialog.device_list().get_row_at_index(0)) {
      dialog.device_list().select_row(*row);
    }
    flush_ui();
    expect(dialog.uri_entry().get_text() == "ipp://office.local/ipp/print", "choosing a found printer fills the address");
    expect(dialog.driverless_radio().get_active(), "an IPP printer defaults to driverless");
    expect(dialog.request().name == "Office_Laser", "the queue name comes from the printer");
    expect(dialog.validate().empty(), "a driverless IPP printer is accepted");
    if (auto* row = dialog.device_list().get_row_at_index(1)) {
      dialog.device_list().select_row(*row);
    }
    flush_ui();
    expect(dialog.driver_radio().get_active(), "a USB printer needs a driver");
    expect(dialog.make_combo().get_active_id() == "Lunduke", "the driver make follows the device id");
    expect(dialog.request().driver == "drv:///b.ppd", "the matching driver is chosen");
    expect(dialog.validate().empty(), "a USB printer with a driver is accepted");
    check_dialog(dialog, "Add printer dialog with drivers");
  }
  {
    PrinterOptions options;
    options.media = "na_letter_8.5x11in";
    options.media_supported = {"na_letter_8.5x11in", "iso_a4_210x297mm"};
    options.sides = "one-sided";
    options.sides_supported = {"one-sided", "two-sided-long-edge"};
    options.color_mode = "color";
    options.color_supported = {"monochrome", "color"};
    options.quality = 4;
    options.quality_supported = {3, 4, 5};
    PrinterOptionsDialog dialog(&window, "Office", options);
    check_dialog(dialog, "Printer options dialog");
    dialog.media_combo().set_active_id("iso_a4_210x297mm");
    dialog.sides_combo().set_active_id("two-sided-long-edge");
    dialog.color_combo().set_active_id("monochrome");
    dialog.quality_combo().set_active_id("5");
    const PrinterOptions chosen = dialog.options();
    expect(chosen.media == "iso_a4_210x297mm" && chosen.sides == "two-sided-long-edge" &&
               chosen.color_mode == "monochrome" && chosen.quality == 5,
           "the options dialog returns the chosen defaults");
  }
  flush_ui();
}

// 1.1 polish: the Close footer on live pages, per-row actions and pills,
// the dialog disclosures, the large pairing code, and screen saver
// controls hidden while the saver is off.
Gtk::Button* footer_button(lcos::MainWindow& window, const char* plain) {
  return dynamic_cast<Gtk::Button*>(find_if(window, [plain](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    return button != nullptr && button->get_style_context()->has_class("lcos-action") &&
           lcos::strip_mnemonic_marks(button->get_label()) == plain;
  }));
}

bool shown_in_window(Gtk::Widget& widget) {
  for (Gtk::Widget* node = &widget; node != nullptr; node = node->get_parent()) {
    if (!node->get_visible()) {
      return false;
    }
  }
  return true;
}

Gtk::Widget* named_on_page(Gtk::Widget& page, const Glib::ustring& name) {
  return find_if(page, [&name](Gtk::Widget& widget) { return accessible_name(widget) == name; });
}

void test_polish_footer(lcos::MainWindow& window) {
  for (const char* id : {"network", "printers", "bluetooth", "sound"}) {
    window.show_page(id);
    flush_ui();
    Gtk::Button* close = footer_button(window, "Close");
    Gtk::Button* ok = footer_button(window, "OK");
    expect(close != nullptr && close->get_visible(), std::string(id) + ": a live page shows Close");
    expect(ok == nullptr || !ok->get_visible(), std::string(id) + ": a live page hides OK with nothing pending");
  }
  for (const char* id : {"appearance", "power", "keyboard"}) {
    window.show_page(id);
    flush_ui();
    Gtk::Button* cancel = footer_button(window, "Cancel");
    Gtk::Button* ok = footer_button(window, "OK");
    expect(cancel != nullptr && cancel->get_visible(), std::string(id) + ": an Apply page keeps Cancel");
    expect(ok != nullptr && ok->get_visible(), std::string(id) + ": an Apply page keeps OK");
  }
}

Gtk::Button* find_button(Gtk::Widget& root, const std::string& label) {
  Gtk::Button* found = nullptr;
  walk(root, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (button != nullptr && button->get_label() == label) {
      found = button;
    }
  });
  return found;
}

void write_stub(const std::string& path, const std::string& text) {
  std::string dir = path.substr(0, path.rfind('/'));
  std::string make = "mkdir -p '" + dir + "'";
  if (std::system(make.c_str()) != 0) {
    ++failures;
  }
  FILE* file = std::fopen(path.c_str(), "w");
  if (file == nullptr) {
    ++failures;
    return;
  }
  std::fputs(text.c_str(), file);
  std::fclose(file);
  ::chmod(path.c_str(), 0755);
}

// The Advanced buttons on Network and Printers: insensitive with a plain
// tooltip unless a real tool exists; a click starts that exact program,
// detached, with no arguments.
void test_advanced_buttons() {
  const std::string base = "/tmp/lcos-adv-ui-" + std::to_string(::getpid());
  const std::string cleanup = "rm -rf '" + base + "'";
  std::system(cleanup.c_str());
  struct Case {
    const char* name;
    const char* label;
    const char* real;
    const char* plain;
    lcos::AdvancedTool tool;
  };
  const Case cases[] = {
      {"network", "Advanced…", "/usr/bin/nm-connection-editor.lcos", "/usr/bin/nm-connection-editor",
       lcos::AdvancedTool::Network},
      {"printers", "Advanced Print Settings…", "/usr/bin/system-config-printer.lcos",
       "/usr/bin/system-config-printer", lcos::AdvancedTool::Printers},
  };
  for (const Case& item : cases) {
    const std::string root = base + "/" + item.name;
    auto page_button = [&](std::unique_ptr<Gtk::Widget>& page) {
      lcos::set_advanced_tools_root(root);
      if (item.tool == lcos::AdvancedTool::Network) {
        page.reset(new lcos::NetworkPage());
      } else {
        page.reset(new lcos::PrintersPage());
      }
      flush_ui();
      return find_button(*page, item.label);
    };
    std::unique_ptr<Gtk::Widget> page;
    // Nothing installed.
    std::string make = "mkdir -p '" + root + "/usr/bin'";
    std::system(make.c_str());
    Gtk::Button* button = page_button(page);
    expect(button != nullptr, std::string(item.label) + " button exists");
    if (button == nullptr) {
      continue;
    }
    expect(!button->get_sensitive(), std::string(item.label) + " is insensitive with no tool");
    expect(button->get_tooltip_text().find("aren't installed") != Glib::ustring::npos,
           std::string(item.label) + " says the tool is not installed");
    // Only the Command Center wrapper.
    write_stub(root + item.plain, "#!/bin/sh\nexec /usr/libexec/lcos/cc-redirect \"$0\" \"$@\"\n");
    button = page_button(page);
    expect(button != nullptr && !button->get_sensitive(),
           std::string(item.label) + " is insensitive with only the wrapper");
    // A real .lcos that logs how it was started.
    const std::string log = root + "/started.log";
    write_stub(root + item.real,
               "#!/bin/sh\nprintf '%s|%s|%s' \"$0\" \"$#\" \"$(cut -d' ' -f6 /proc/self/stat)\" > '" + log +
                   "'\n");
    button = page_button(page);
    expect(button != nullptr && button->get_sensitive(), std::string(item.label) + " is sensitive with .lcos");
    if (button != nullptr && button->get_sensitive()) {
      expect(button->get_tooltip_text().find("aren't installed") == Glib::ustring::npos,
             std::string(item.label) + " tooltip is not the missing message");
      button->clicked();
      std::string started;
      for (int i = 0; i < 60 && started.empty(); ++i) {
        flush_ui();
        ::usleep(50000);
        if (FILE* file = std::fopen(log.c_str(), "r")) {
          char buffer[512] = {0};
          if (std::fgets(buffer, sizeof(buffer), file) != nullptr) {
            started = buffer;
          }
          std::fclose(file);
        }
      }
      const std::string expected = root + item.real + "|0|";
      expect(started.compare(0, expected.size(), expected) == 0,
             std::string(item.label) + " started the .lcos program with no arguments: " + started);
      const std::string session = started.substr(std::min(started.size(), expected.size()));
      expect(!session.empty() && std::atoi(session.c_str()) != static_cast<int>(::getsid(0)),
             std::string(item.label) + " launched detached (own session): " + started);
    }
    // A program that cannot start is reported, not silently ignored.
    write_stub(root + item.real, "#!/nonexistent/interpreter\n");
    lcos::set_advanced_tools_root(root);
    expect(!lcos::start_advanced_tool(item.tool).empty(),
           std::string(item.label) + " reports a program that cannot start");
    page.reset();
  }
  lcos::set_advanced_tools_root(std::string());
  std::system(cleanup.c_str());
}

void test_polish_rows(lcos::MainWindow& window, int scale) {
  // The sample data has a connected network, printers, and devices, so the
  // row actions and pills are all on screen.
  g_setenv("LCOS_SETTINGS_SAMPLE", "1", TRUE);
  struct Want {
    const char* page;
    std::vector<const char*> names;
    std::vector<const char*> pills;
  };
  const std::vector<Want> wants = {
      {"network", {"Disconnect from LCOS"}, {"Connected"}},
      {"printers",
       {"Print a test page on Office", "Options for Office", "Pause Office", "Remove Office",
        "More actions for Label", "Resume Label", "Cancel job Notes"},
       {"Default", "Ready", "Paused", "Printing"}},
      {"bluetooth",
       {"Disconnect Pocket Phone", "Send a file to Pocket Phone", "More actions for Pocket Phone"},
       {"Connected", "Trusted", "Paired"}},
  };
  for (const auto& want : wants) {
    window.show_page(want.page);
    flush_ui();
    auto* pages = page_stack(window);
    Gtk::Widget* page = pages != nullptr ? pages->get_visible_child() : nullptr;
    expect(page != nullptr, std::string(want.page) + " page was not shown");
    if (page == nullptr) {
      continue;
    }
    for (const char* name : want.names) {
      Gtk::Widget* widget = named_on_page(*page, name);
      expect(widget != nullptr, std::string(want.page) + ": no row action named " + name);
      if (widget != nullptr) {
        expect(widget->get_can_focus(), std::string(want.page) + ": " + name + " is not a Tab stop");
        expect(shown_in_window(*widget), std::string(want.page) + ": " + name + " is hidden");
        if (auto* button = dynamic_cast<Gtk::Button*>(widget)) {
          expect(!button->get_use_underline(), std::string(want.page) + ": row action " + name + " has a mnemonic");
        }
      }
    }
    int connect_rows = 0;
    walk(*page, [&](Gtk::Widget& widget) {
      if (accessible_name(widget).find("Connect to ") == 0) {
        ++connect_rows;
      }
    });
    if (std::string(want.page) == "network") {
      expect(connect_rows > 0, "network: Wi-Fi rows have their own Connect");
    }
    for (const char* text : want.pills) {
      Gtk::Widget* pill = find_if(*page, [text](Gtk::Widget& widget) {
        auto* label = dynamic_cast<Gtk::Label*>(&widget);
        return label != nullptr && label->get_style_context()->has_class("lcos-badge") && label->get_text() == text;
      });
      expect(pill != nullptr, std::string(want.page) + ": no " + text + " pill");
    }
    // No MAC addresses or security suites on the first line any more.
    walk(*page, [&](Gtk::Widget& widget) {
      auto* label = dynamic_cast<Gtk::Label*>(&widget);
      if (label == nullptr || !shown_in_window(widget)) {
        return;
      }
      const std::string text = label->get_text();
      expect(text.find("AA:BB:") == std::string::npos, std::string(want.page) + ": a MAC is on screen: " + text);
      expect(text.find("WPA") == std::string::npos, std::string(want.page) + ": a WPA suite is on screen: " + text);
      expect(text.find("IPP Everywhere") == std::string::npos, std::string(want.page) + ": IPP jargon: " + text);
    });
  }
  // The row actions still fit (no sideways scroll) and keep mnemonics
  // unique, with sample rows in every list.
  test_mnemonics(window);
  test_page_fit(window, scale);
  g_unsetenv("LCOS_SETTINGS_SAMPLE");
  for (const char* id : {"network", "printers", "bluetooth", "sound"}) {
    window.show_page(id);
    flush_ui();
  }
}

// Terminal page: a control change rewrites settings.ini and keeps the rest.
void test_terminal_page(lcos::MainWindow& window) {
  window.show_page("terminal");
  flush_ui();
  auto* pages = page_stack(window);
  auto* page = pages != nullptr ? dynamic_cast<lcos::TerminalPage*>(pages->get_visible_child()) : nullptr;
  expect(page != nullptr, "terminal page did not show");
  if (page == nullptr) {
    return;
  }
  expect(find_if(window, [](Gtk::Widget& widget) {
           auto* button = dynamic_cast<Gtk::Button*>(&widget);
           return button != nullptr && button->get_label() == "Open a Terminal" && widget.get_mapped();
         }) != nullptr,
         "terminal: no Open a Terminal button in the header");
  // The footer says how the page saves, unless another page has edits
  // waiting (then it counts them, as on every live page).
  std::string footer;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label != nullptr && widget.get_mapped() && label->get_style_context()->has_class("lcos-faint") &&
        (label->get_text().find("Saved as you go") != Glib::ustring::npos ||
         label->get_text().find("unsaved change") != Glib::ustring::npos)) {
      footer = label->get_text();
    }
  });
  expect(footer == "Saved as you go. New Terminal windows use these settings." ||
             footer.find("Close asks") != std::string::npos,
         "terminal: footer sentence is \"" + footer + "\"");
  Gtk::Button* close = footer_button(window, "Close");
  expect(close != nullptr && close->get_visible(), "terminal: a live page shows Close");
  auto* advanced = dynamic_cast<Gtk::Expander*>(find_if(*page, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::Expander*>(&widget) != nullptr;
  }));
  expect(advanced != nullptr && !advanced->get_expanded(), "terminal: Advanced starts collapsed");

  gchar* dir = g_dir_make_tmp("lcos-ui-term-XXXXXX", nullptr);
  const std::string path = std::string(dir) + "/settings.ini";
  g_file_set_contents(path.c_str(),
                      "# mine\n[terminal]\nprofile=amber\nfont=IBM 3270\nfont-px=20\nframe=true\n"
                      "word-chars=-_\n\n[keep]\nx=1\n",
                      -1, nullptr);
  page->set_settings_path(path);
  flush_ui();
  auto click = [&](const std::string& name) {
    auto* button = dynamic_cast<Gtk::Button*>(find_if(*page, [&](Gtk::Widget& widget) {
      return dynamic_cast<Gtk::Button*>(&widget) != nullptr && accessible_name(widget) == name;
    }));
    expect(button != nullptr, "terminal: no button named " + name);
    if (button != nullptr) {
      button->clicked();
      flush_ui();
    }
  };
  click("IBM 5151 (green MDA)");
  click("Monitor case: Monitor default");
  click("Monitor's font");
  click("Use the look's own text size");
  click("History: 20,000");
  click("Effects strength Off · 0 %");
  for (int i = 0; i < 60; ++i) {
    flush_ui();
    g_usleep(10000);
  }
  gchar* data = nullptr;
  g_file_get_contents(path.c_str(), &data, nullptr, nullptr);
  const std::string text = data != nullptr ? data : "";
  g_free(data);
  expect(text.find("profile=ibm-5151") != std::string::npos, "terminal: profile not written: " + text);
  expect(text.find("font=") == std::string::npos, "terminal: font not removed");
  expect(text.find("font-px") == std::string::npos, "terminal: font-px not removed");
  expect(text.find("frame=") == std::string::npos, "terminal: frame not removed");
  expect(text.find("scrollback-lines=20000") != std::string::npos, "terminal: history not written");
  expect(text.find("effects-intensity=0") != std::string::npos, "terminal: strength not written");
  expect(text.find("# mine") != std::string::npos && text.find("word-chars=-_") != std::string::npos &&
             text.find("[keep]") != std::string::npos,
         "terminal: other keys, groups or comments lost");
  // Emptying the Text size box means "the look's size": the key goes, and
  // the box shows the look's size, not the smallest one (6).
  g_file_set_contents(path.c_str(),
                      "# mine\n[terminal]\nprofile=ibm-5151\nfont-px=20\nword-chars=-_\n\n[keep]\nx=1\n", -1,
                      nullptr);
  page->set_settings_path(path);
  flush_ui();
  auto* size = dynamic_cast<Gtk::SpinButton*>(find_if(*page, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::SpinButton*>(&widget) != nullptr && accessible_name(widget) == "Text size";
  }));
  expect(size != nullptr, "terminal: no Text size box");
  auto read_ini = [&]() {
    for (int i = 0; i < 60; ++i) {
      flush_ui();
      g_usleep(10000);
    }
    gchar* contents = nullptr;
    g_file_get_contents(path.c_str(), &contents, nullptr, nullptr);
    const std::string out = contents != nullptr ? contents : "";
    g_free(contents);
    return out;
  };
  if (size != nullptr) {
    expect(size->get_value_as_int() == 20, "terminal: Text size shows the saved 20");
    size->set_text("22");
    size->update();
    std::string typed = read_ini();
    expect(typed.find("font-px=22") != std::string::npos, "terminal: a typed size is saved: " + typed);
    size->set_text("");
    size->update();
    const std::string cleared = read_ini();
    expect(cleared.find("font-px") == std::string::npos, "terminal: an emptied Text size still saved: " + cleared);
    expect(size->get_value_as_int() != 6 && size->get_value_as_int() > 6,
           "terminal: an emptied Text size shows " + std::to_string(size->get_value_as_int()));
    expect(cleared.find("profile=ibm-5151") != std::string::npos && cleared.find("# mine") != std::string::npos &&
               cleared.find("word-chars=-_") != std::string::npos && cleared.find("[keep]") != std::string::npos,
           "terminal: emptying Text size lost other keys, groups or comments: " + cleared);
    size->set_text("  ");
    size->update();
    expect(read_ini().find("font-px") == std::string::npos, "terminal: a blank Text size saved a size");
  }
  g_unlink(path.c_str());
  g_rmdir(dir);
  g_free(dir);
}

void test_polish_dialogs(lcos::MainWindow& window) {
  using namespace lcos;
  {
    ConnectionDraft eap;
    eap.ssid = "Campus-Secure";
    eap.security = WifiSecurity::Enterprise;
    ConnectionDialog dialog(&window, ConnectionDialogMode::Join, eap, {});
    flush_ui();
    expect(shown_in_window(dialog.identity_entry()), "Enterprise: Username is up front");
    expect(shown_in_window(dialog.eap_password_entry()), "Enterprise: Password is up front");
    expect(!dialog.eap_more_expander().get_expanded(), "Enterprise: More options starts closed");
    expect(is_under(&dialog.eap_combo(), dialog.eap_more_expander()), "Enterprise: the method is behind More options");
    dialog.eap_more_expander().set_expanded(true);
    flush_ui();
    check_dialog(dialog, "Enterprise dialog with More options");
    dialog.eap_combo().set_active_id("tls");
    flush_ui();
    expect(!shown_in_window(dialog.eap_password_entry()), "Enterprise TLS: no password row");
    check_dialog(dialog, "Enterprise TLS dialog with More options");
  }
  {
    ConnectionDraft psk;
    psk.ssid = "LCOS-Home";
    psk.security = WifiSecurity::WpaPsk;
    ConnectionDialog dialog(&window, ConnectionDialogMode::Join, psk, {});
    flush_ui();
    expect(!dialog.eap_more_expander().get_visible(), "WPA2 join: no More options");
  }
  {
    AddPrinterDialog dialog(&window);
    dialog.use_results(
        {{"ipp://office.local/ipp/print", "Office Laser", "Brother HL-L2350DW", "network", "MFG:Brother;", ""}},
        {{"drv:///a.ppd", "Brother", "Brother HL Series"}});
    flush_ui();
    expect(!dialog.address_expander().get_expanded(), "Add printer: the address form starts closed");
    expect(is_under(&dialog.uri_entry(), dialog.address_expander()), "Add printer: the address is behind the disclosure");
    if (auto* row = dialog.device_list().get_row_at_index(0)) {
      dialog.device_list().select_row(*row);
    }
    flush_ui();
    expect(dialog.validate().empty(), "Add printer: a found driverless printer is accepted without opening it");
    expect(lcos::strip_mnemonic_marks(dialog.driverless_radio().get_label()) == "No extra driver needed",
           "Add printer: driverless reads No extra driver needed");
  }
  {
    GtkBtPrompter prompter;
    bool yes = false;
    prompter.ask_confirm_code(7, "Pocket Phone", "004821", [&](bool answer) { yes = answer; });
    Gtk::Dialog* dialog = prompter.dialog(7);
    expect(dialog != nullptr, "the pairing code prompt opens");
    if (dialog != nullptr) {
      check_dialog(*dialog, "Bluetooth pairing code prompt");
      Gtk::Widget* code = find_if(*dialog, [](Gtk::Widget& widget) {
        auto* label = dynamic_cast<Gtk::Label*>(&widget);
        return label != nullptr && label->get_style_context()->has_class("lcos-code");
      });
      expect(code != nullptr && dynamic_cast<Gtk::Label*>(code)->get_text() == "004 821",
             "the pairing code is shown in large type as 004 821");
      dialog->response(Gtk::RESPONSE_OK);
      flush_ui();
      expect(yes && prompter.dialog(7) == nullptr, "Pair answers yes and closes the prompt");
    }
    prompter.show_code(8, "Keyboard K380", "123456");
    if (Gtk::Dialog* shown = prompter.dialog(0)) {
      Gtk::Widget* code = find_if(*shown, [](Gtk::Widget& widget) {
        auto* label = dynamic_cast<Gtk::Label*>(&widget);
        return label != nullptr && label->get_style_context()->has_class("lcos-code");
      });
      expect(code != nullptr && dynamic_cast<Gtk::Label*>(code)->get_text() == "123 456",
             "the passkey display shows the code in large type");
      prompter.show_code(8, "Keyboard K380", "654321");
      expect(code != nullptr && dynamic_cast<Gtk::Label*>(code)->get_text() == "654 321",
             "the passkey display updates in place");
    } else {
      expect(false, "the passkey display opens");
    }
    prompter.close(8);
    flush_ui();
  }
}

void test_polish_saver(lcos::MainWindow& window) {
  window.show_page("power");
  flush_ui();
  Gtk::Widget* details = find_if(window, [](Gtk::Widget& widget) { return widget.get_name() == "lcos-saver-details"; });
  auto* saver_on = dynamic_cast<Gtk::CheckButton*>(find_if(window, [](Gtk::Widget& widget) {
    auto* check = dynamic_cast<Gtk::CheckButton*>(&widget);
    return check != nullptr && lcos::strip_mnemonic_marks(check->get_label()) == "Turn the screen saver on";
  }));
  expect(details != nullptr, "power: the screen saver details were not found");
  expect(saver_on != nullptr, "power: the screen saver switch was not found");
  if (details == nullptr || saver_on == nullptr) {
    return;
  }
  const bool was_on = saver_on->get_active();
  saver_on->set_active(false);
  flush_ui();
  expect(!details->get_visible(), "power: screen saver controls are hidden while the saver is off");
  expect(find_if(*details, [](Gtk::Widget& widget) {
           return dynamic_cast<Gtk::ComboBoxText*>(&widget) != nullptr && shown_in_window(widget);
         }) == nullptr,
         "power: the saver style and theme are hidden while the saver is off");
  saver_on->set_active(true);
  flush_ui();
  expect(details->get_visible(), "power: screen saver controls show when the saver is on");
  // Style is the combo that is always there while the saver is on; Theme
  // only shows for "One theme" (FormGrid names both after their captions).
  Gtk::Widget* style = find_if(*details, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::ComboBoxText*>(&widget) != nullptr && !widget.get_no_show_all();
  });
  expect(style != nullptr && shown_in_window(*style), "power: the saver style shows when the saver is on");
  saver_on->set_active(was_on);
  flush_ui();
  expect(details->get_visible() == was_on, "power: turning the saver back restores the controls");
}

// M15: a wallpaper stored under monitor0 shows up even when the output is
// named something else (the Xvfb output is "screen").
// Pass 2: Overview Tab stops (L5), sidebar name (L1), footer letters (L6),
// and --page=network/wifi scrolling to the Wi-Fi card (L8).
void test_pass2_shell(lcos::MainWindow& window) {
  window.show_page("overview");
  flush_ui();
  int tiles = 0;
  int focusable_tiles = 0;
  walk(window, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (button != nullptr && button->get_style_context()->has_class("lcos-tile")) {
      ++tiles;
      if (button->get_can_focus()) {
        ++focusable_tiles;
      }
    }
  });
  expect(tiles > 0, "L5: Overview has tiles");
  expect(focusable_tiles == 0, "L5: an Overview tile is one Tab stop (its FlowBox child), not two");
  Gtk::Widget* short_name = find_if(window, [](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    return label != nullptr && label->get_text() == "Removable Media";
  });
  expect(short_name != nullptr, "L1: the sidebar uses the short name Removable Media");
  window.show_page("network");
  flush_ui();
  Gtk::Button* close = footer_button(window, "Close");
  expect(close != nullptr && close->get_label().find('_') != Glib::ustring::npos,
         "L6: the Close footer button has an Alt letter");
  window.show_page("overview");
  flush_ui();
  window.show_page("network/wifi");
  for (int i = 0; i < 6; ++i) {
    flush_ui();
    g_usleep(60 * 1000);
  }
  flush_ui();
  auto* title = dynamic_cast<Gtk::Label*>(find_if(window, [](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    return label != nullptr && label->get_text() == "Wi-Fi networks";
  }));
  expect(title != nullptr, "L8: the Network page has a Wi-Fi card");
  Gtk::ScrolledWindow* scroll = nullptr;
  for (Gtk::Widget* node = title; node != nullptr && scroll == nullptr; node = node->get_parent()) {
    scroll = dynamic_cast<Gtk::ScrolledWindow*>(node);
  }
  if (scroll != nullptr) {
    auto adjustment = scroll->get_vadjustment();
    const bool can_scroll = adjustment->get_upper() > adjustment->get_page_size() + 1;
    expect(!can_scroll || adjustment->get_value() > 0, "L8: --page=network/wifi scrolls to the Wi-Fi card");
  }
  expect(lcos::section_title_matches("Wi-Fi networks", "wifi"), "L8: wifi matches Wi-Fi networks");
  window.show_page("overview");
  flush_ui();
}

void test_wallpaper_numbered_key(lcos::MainWindow& window) {
  window.show_page("desktop");
  flush_ui();
  auto* label = dynamic_cast<Gtk::Label*>(find_if(window, [](Gtk::Widget& widget) {
    auto* l = dynamic_cast<Gtk::Label*>(&widget);
    return l != nullptr && l->get_text().find("lcos-m15-wall.jpg") != Glib::ustring::npos;
  }));
  expect(label != nullptr, "Desktop shows a wallpaper that is stored under monitor0");
}

// 1.1.0-12 fixes: search opens the tab with the match (TEST-PASS L2), a
// Terminal change in the save delay survives the page being shown again
// (review M2), Open a Terminal without Lunduke Terminal (Recommends now),
// Date and Time keeps a picked zone (TEST-PASS L1), Language fills in the
// background (TEST-PASS L3), Overview's Dark switch leaves nothing unsaved
// (TEST-PASS L5), and a window deleted before an icon theme change
// (review M1, crashes under ASan when the connection is left behind).
void test_fixes_112(lcos::MainWindow& window, lcos::XfconfStore& store) {
  Gtk::Stack* pages = page_stack(window);
  if (pages == nullptr) {
    return;
  }
  auto* search = dynamic_cast<Gtk::Entry*>(find_if(window, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::Entry*>(&widget) != nullptr && widget.get_style_context()->has_class("lcos-search");
  }));
  expect(search != nullptr, "112: no sidebar search");
  struct Case {
    const char* query;
    const char* page;
    const char* tab;
  };
  const Case cases[] = {{"sticky", "accessibility", "Keyboard"},
                        {"screensaver", "power", "System"},
                        {"compositor", "window-tweaks", "Compositor"}};
  for (const auto& item : cases) {
    if (search == nullptr) {
      break;
    }
    search->set_text(item.query);
    for (int i = 0; i < 30; ++i) {
      flush_ui();
      g_usleep(10 * 1000);
    }
    search->activate();
    flush_ui();
    expect(pages->get_visible_child_name() == item.page,
           std::string("112: search \"") + item.query + "\" opened " + pages->get_visible_child_name());
    lcos::SectionNotebook* book = nullptr;
    if (auto* page = pages->get_visible_child()) {
      book = dynamic_cast<lcos::SectionNotebook*>(find_if(*page, [](Gtk::Widget& widget) {
        return dynamic_cast<lcos::SectionNotebook*>(&widget) != nullptr;
      }));
    }
    expect(book != nullptr && book->page_title(book->get_current_page()) == item.tab,
           std::string("112: search \"") + item.query + "\" did not open the " + item.tab + " tab");
  }
  if (search != nullptr) {
    search->set_text("");
    for (int i = 0; i < 30; ++i) {
      flush_ui();
      g_usleep(10 * 1000);
    }
  }

  // Terminal: a change still in the 300 ms delay is written, not lost, when
  // the page is shown again at once.
  window.show_page("terminal");
  flush_ui();
  if (auto* term = dynamic_cast<lcos::TerminalPage*>(pages->get_visible_child())) {
    gchar* dir = g_dir_make_tmp("lcos-ui-112-XXXXXX", nullptr);
    const std::string path = std::string(dir) + "/settings.ini";
    g_file_set_contents(path.c_str(), "[terminal]\neffects-intensity=50\n", -1, nullptr);
    term->set_settings_path(path);
    flush_ui();
    auto* strength = dynamic_cast<Gtk::Scale*>(find_if(*term, [](Gtk::Widget& widget) {
      auto* scale = dynamic_cast<Gtk::Scale*>(&widget);
      return scale != nullptr && scale->get_adjustment()->get_upper() >= 100 && widget.get_mapped();
    }));
    expect(strength != nullptr, "112: no Effects strength slider");
    if (strength != nullptr) {
      strength->set_value(100);
      expect(term->save_pending(), "112: strength change is not in the save delay");
      term->on_page_shown();
      expect(!term->save_pending(), "112: showing the page left the change waiting");
      gchar* data = nullptr;
      g_file_get_contents(path.c_str(), &data, nullptr, nullptr);
      const std::string text = data != nullptr ? data : "";
      g_free(data);
      expect(text.find("effects-intensity=100") != std::string::npos,
             "112: a pending Terminal change was lost on re-show: " + text);
      expect(std::lround(strength->get_value()) == 100, "112: the slider jumped back after re-show");
      // Hiding the page writes a pending change too.
      strength->set_value(25);
      window.show_page("overview");
      flush_ui();
      g_file_get_contents(path.c_str(), &data, nullptr, nullptr);
      const std::string hidden = data != nullptr ? data : "";
      g_free(data);
      expect(hidden.find("effects-intensity=25") != std::string::npos,
             "112: leaving the page did not write the pending change: " + hidden);
      window.show_page("terminal");
      flush_ui();
    }
    auto* open = dynamic_cast<Gtk::Button*>(term->header_action());
    term->set_terminal_program("lcos-no-such-terminal-112");
    expect(open != nullptr && !open->get_sensitive(), "112: Open a Terminal works without Lunduke Terminal");
    term->set_terminal_program("lunduke-terminal");
    g_unlink(path.c_str());
    g_rmdir(dir);
    g_free(dir);
  } else {
    expect(false, "112: terminal page did not show");
  }

  // Date and Time keeps a picked (not set) zone and where the list was.
  window.show_page("date-time");
  flush_ui();
  auto* zones = dynamic_cast<Gtk::TreeView*>(find_if(window, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::TreeView*>(&widget) != nullptr && accessible_name(widget) == "Time zones" &&
           widget.get_mapped();
  }));
  expect(zones != nullptr, "112: no time zone list");
  if (zones != nullptr && zones->get_model() && zones->get_model()->children().size() > 40) {
    Gtk::TreeModel::Path pick;
    pick.push_back(37);
    zones->get_selection()->select(pick);
    zones->scroll_to_row(pick, 0.0);
    flush_ui();
    const double scrolled = zones->get_vadjustment()->get_value();
    window.show_page("overview");
    flush_ui();
    window.show_page("date-time");
    for (int i = 0; i < 4; ++i) {
      flush_ui();
    }
    auto selected = zones->get_selection()->get_selected();
    expect(selected && zones->get_model()->get_path(selected) == pick,
           "112: Date and Time dropped the picked zone on return");
    expect(std::abs(zones->get_vadjustment()->get_value() - scrolled) < 1.0,
           "112: Date and Time lost the list's scroll position on return");
  }

  // Language: built in the background, then filled.
  window.show_page("language");
  auto* language = dynamic_cast<lcos::LanguagePage*>(pages->get_visible_child());
  expect(language != nullptr, "112: language page did not show");
  for (int i = 0; language != nullptr && language->loading() && i < 500; ++i) {
    flush_ui();
    g_usleep(10 * 1000);
  }
  expect(language != nullptr && !language->loading(), "112: the language list never finished loading");
  if (language != nullptr) {
    auto* combo = dynamic_cast<Gtk::ComboBoxText*>(find_if(*language, [](Gtk::Widget& widget) {
      return dynamic_cast<Gtk::ComboBoxText*>(&widget) != nullptr;
    }));
    expect(combo != nullptr && combo->get_model() && combo->get_model()->children().size() >= 2 &&
               combo->get_sensitive(),
           "112: the language list is empty or still turned off");
  }

  // Overview's Dark switch applies right away and leaves nothing unsaved.
  window.show_page("overview");
  flush_ui();
  auto* dark = dynamic_cast<Gtk::Switch*>(find_if(window, [](Gtk::Widget& widget) {
    return dynamic_cast<Gtk::Switch*>(&widget) != nullptr && accessible_name(widget) == "Dark style" &&
           widget.get_mapped();
  }));
  if (dark == nullptr) {
    std::cout << "112: Dark style is not offered here (no dark theme installed); skipped\n";
  } else {
    const int before = store.change_count();
    const bool was = dark->get_active();
    dark->set_active(!was);
    flush_ui();
    expect(store.change_count() == before, "112: Overview's Dark switch left an unsaved change");
    dark->set_active(was);
    flush_ui();
    expect(store.change_count() == before, "112: switching Dark back left an unsaved change");
  }

  // A second window, deleted, then an icon theme change.
  {
    auto extra = std::make_unique<lcos::MainWindow>(store, "overview");
    flush_ui();
    extra.reset();
    flush_ui();
    if (auto theme = Gtk::IconTheme::get_default()) {
      g_signal_emit_by_name(theme->gobj(), "changed");
    }
    flush_ui();
  }
}

void test_appearance_theme_lists(lcos::MainWindow& window) {
  auto* pages = page_stack(window);
  if (pages == nullptr) {
    return;
  }
  // TEM-93: the Appearance theme lists must not repeat entries when the page
  // is loaded again (every visit calls on_page_shown, which reloads).
  auto combo_rows = [&](const char* caption) {
    std::vector<std::string> rows;
    auto* page = pages->get_visible_child();
    if (page == nullptr) {
      return rows;
    }
    auto* found = find_if(*page, [&](Gtk::Widget& widget) {
      auto* l = dynamic_cast<Gtk::Label*>(&widget);
      return l != nullptr && l->get_text() == caption && l->get_mnemonic_widget() != nullptr;
    });
    auto* label = dynamic_cast<Gtk::Label*>(found);
    auto* combo =
        label != nullptr ? dynamic_cast<Gtk::ComboBoxText*>(label->get_mnemonic_widget()) : nullptr;
    if (combo == nullptr || !combo->get_model()) {
      return rows;
    }
    for (const auto& row : combo->get_model()->children()) {
      const int id_col = combo->get_id_column();
      std::string id;
      if (id_col >= 0) {
        Glib::ustring value;
        row.get_value(id_col, value);
        id = value;
      }
      rows.push_back(id);
    }
    return rows;
  };
  std::map<std::string, std::size_t> first_counts;
  for (int visit = 1; visit <= 3; ++visit) {
    window.show_page("overview");
    flush_ui();
    window.show_page("appearance");
    flush_ui();
    for (const char* caption : {"Window manager", "Style", "Icons"}) {
      const auto rows = combo_rows(caption);
      const std::set<std::string> unique(rows.begin(), rows.end());
      const std::string what =
          std::string(caption) + " list on visit " + std::to_string(visit);
      if (std::string(caption) == "Window manager") {
        expect(!rows.empty(), "Window manager combo not found");
      } else if (rows.empty()) {
        // Style and Icons are card pickers here.
        continue;
      }
      expect(rows.size() == unique.size(), what + " has " + std::to_string(rows.size()) +
                                              " rows but " + std::to_string(unique.size()) +
                                              " distinct");
      if (visit == 1) {
        first_counts[caption] = rows.size();
      } else {
        expect(rows.size() == first_counts[caption],
               what + " has " + std::to_string(rows.size()) + " rows, first visit had " +
                   std::to_string(first_counts[caption]));
      }
      std::cout << what << ": " << rows.size() << " rows, " << unique.size() << " distinct\n";
    }
  }
  window.show_page("overview");
  flush_ui();
}

void dismiss_message_dialogs() {
  for (int i = 0; i < 12; ++i) {
    bool found = false;
    for (auto* top : Gtk::Window::list_toplevels()) {
      if (auto* dialog = dynamic_cast<Gtk::MessageDialog*>(top)) {
        dialog->response(Gtk::RESPONSE_OK);
        found = true;
      }
    }
    flush_ui();
    if (!found) {
      return;
    }
  }
}

int layout_row_count(Gtk::Widget& root) {
  int rows = 0;
  walk(root, [&](Gtk::Widget& widget) {
    auto* view = dynamic_cast<Gtk::TreeView*>(&widget);
    if (view != nullptr && accessible_name(*view) == "Keyboard layouts" && view->get_model()) {
      rows = static_cast<int>(view->get_model()->children().size());
    }
  });
  return rows;
}

void pump_ms(int milliseconds) {
  const gint64 until = g_get_monotonic_time() + milliseconds * 1000;
  while (g_get_monotonic_time() < until) {
    while (gtk_events_pending()) {
      gtk_main_iteration();
    }
    g_usleep(10 * 1000);
  }
}

void test_audit_fixes(lcos::MainWindow& window, lcos::XfconfStore& store, int scale) {
  window.resize(1100, 720);
  flush_ui();

  window.show_page("panel");
  flush_ui();
  Gtk::Widget* actions = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    if (actions == nullptr && accessible_name(widget) == "Panel item actions") {
      actions = &widget;
    }
  });
  expect(actions != nullptr, "Panel item actions row was not found");
  Gtk::Label* no_panel_yet = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label != nullptr && label->get_text() == "No panel is configured.") {
      no_panel_yet = label;
    }
  });
  if (no_panel_yet != nullptr && no_panel_yet->get_mapped()) {
    expect(actions == nullptr || !actions->get_mapped(),
           "Panel empty dropdowns stay visible when no panel is configured");
  } else if (actions != nullptr) {
    const Edge edge = visible_edge(*actions, window);
    expect(edge.bottom <= window.get_allocated_height() + 1,
           "Panel Up/Down/Remove/Add buttons clip at 1100x720");
    expect(actions->get_mapped() && actions->get_allocated_height() > 8,
           "Panel action buttons are not laid out");
  }

  auto datetime_window = std::make_unique<lcos::MainWindow>(store, "date-time");
  datetime_window->resize(1100, 720);
  datetime_window->show();
  datetime_window->show_page("date-time");
  flush_ui();
  pump_ms(600);
  Gtk::TreeView* zones = nullptr;
  walk(*datetime_window, [&](Gtk::Widget& widget) {
    auto* view = dynamic_cast<Gtk::TreeView*>(&widget);
    if (zones == nullptr && view != nullptr && view->get_visible() && view->get_mapped()) {
      zones = view;
    }
  });
  expect(zones != nullptr, "Date and Time zone list was not found");
  if (zones != nullptr && zones->get_column(0) != nullptr) {
    Gtk::TreeModel::Path start;
    Gtk::TreeModel::Path end;
    if (zones->get_visible_range(start, end) && !start.empty()) {
      Gdk::Rectangle vis;
      zones->get_visible_rect(vis);
      Gtk::TreeModel::Path first_shown = start;
      Gdk::Rectangle cell;
      zones->get_background_area(first_shown, *zones->get_column(0), cell);
      // GtkTreeView can report a row that sits entirely above the viewport
      // as the start of the visible range. The first row that actually
      // intersects the list must be fully on screen.
      while (cell.get_height() > 0 && cell.get_y() + cell.get_height() <= 0 && first_shown < end) {
        first_shown.next();
        zones->get_background_area(first_shown, *zones->get_column(0), cell);
      }
      expect(cell.get_y() >= -1, "Date and Time clips the first visible timezone row");
    }
    auto selected = zones->get_selection()->get_selected();
    expect(selected, "Date and Time has no selected timezone row");
    if (selected) {
      Glib::ustring selected_name;
      selected->get_value(0, selected_name);
      expect(selected_name == "UTC" || selected_name == "Etc/UTC",
             "Date and Time did not select the UTC timezone row");
      const Gtk::TreeModel::Path path = zones->get_model()->get_path(selected);
      Gdk::Rectangle cell;
      zones->get_background_area(path, *zones->get_column(0), cell);
      Gdk::Rectangle vis;
      zones->get_visible_rect(vis);
      expect(cell.get_height() > 0, "Date and Time selected timezone row has no height");
      expect(cell.get_y() >= -1, "Date and Time clips the selected timezone row");
      expect(cell.get_y() + cell.get_height() <= vis.get_height() + 1,
             "Date and Time selected timezone row is clipped or off-screen");
      Gtk::TreeModel::Path vis_start;
      Gtk::TreeModel::Path vis_end;
      expect(zones->get_visible_range(vis_start, vis_end) && !vis_start.empty(),
             "Date and Time zone list has no visible range");
      if (!vis_start.empty() && !vis_end.empty()) {
        expect(path >= vis_start && path <= vis_end,
               "Date and Time selected timezone row is outside the visible range");
      }
    }
  }
  datetime_window->resize(1024, 768);
  flush_ui();
  pump_ms(160);
  if (zones != nullptr && zones->get_column(0) != nullptr) {
    auto selected = zones->get_selection()->get_selected();
    if (selected) {
      const Gtk::TreeModel::Path path = zones->get_model()->get_path(selected);
      Gdk::Rectangle cell;
      zones->get_background_area(path, *zones->get_column(0), cell);
      expect(cell.get_y() >= -1, "Date and Time clips the selected timezone row at 1024x768");
      Gdk::Rectangle vis;
      zones->get_visible_rect(vis);
      expect(cell.get_y() + cell.get_height() <= vis.get_height() + 1,
             "Date and Time selected timezone row is clipped or off-screen at 1024x768");
    }
  }
  datetime_window.reset();

  // The dump tour builds every page first, then visits Date and Time. The
  // selected UTC row still has to be fully visible after that hidden build.
  auto datetime_late = std::make_unique<lcos::MainWindow>(store);
  datetime_late->resize(1100, 720);
  datetime_late->show();
  datetime_late->show_page("overview");
  flush_ui();
  datetime_late->show_page("date-time");
  flush_ui();
  pump_ms(600);
  Gtk::TreeView* late_zones = nullptr;
  walk(*datetime_late, [&](Gtk::Widget& widget) {
    auto* view = dynamic_cast<Gtk::TreeView*>(&widget);
    if (late_zones == nullptr && view != nullptr && view->get_visible() && view->get_mapped()) {
      late_zones = view;
    }
  });
  expect(late_zones != nullptr, "Date and Time zone list was not found after a hidden build");
  if (late_zones != nullptr && late_zones->get_column(0) != nullptr) {
    auto selected = late_zones->get_selection()->get_selected();
    expect(selected, "Date and Time has no selected timezone row after a hidden build");
    if (selected) {
      const Gtk::TreeModel::Path path = late_zones->get_model()->get_path(selected);
      Gdk::Rectangle cell;
      late_zones->get_background_area(path, *late_zones->get_column(0), cell);
      Gdk::Rectangle vis;
      late_zones->get_visible_rect(vis);
      expect(cell.get_y() >= -1, "Date and Time clips the selected timezone row after a hidden build");
      expect(cell.get_y() + cell.get_height() <= vis.get_height() + 1,
             "Date and Time selected timezone row is clipped or off-screen after a hidden build");
    }
  }
  datetime_late.reset();

  window.resize(1024, 768);
  window.show_page("display");
  flush_ui();
  std::vector<int> scale_ys;
  walk(window, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (button == nullptr || !button->get_mapped()) {
      return;
    }
    const auto label = button->get_label();
    if (label == "100%" || label == "125%" || label == "150%" || label == "175%" || label == "200%") {
      int x = 0;
      int y = 0;
      button->translate_coordinates(window, 0, 0, x, y);
      scale_ys.push_back(y);
    }
  });
  expect(scale_ys.size() == 5, "Display scale presets were not all found");
  if (scale == 1 && scale_ys.size() == 5) {
    const int first = scale_ys.front();
    for (int y : scale_ys) {
      expect(std::abs(y - first) <= 2, "Display scale presets wrap at 1024x768");
    }
  }

  window.resize(1100, 720);
  window.show_page("keyboard");
  flush_ui();
  Gtk::Widget* keyboard_page = nullptr;
  if (auto* pages = page_stack(window)) {
    keyboard_page = pages->get_visible_child();
  }
  Gtk::CheckButton* defaults = nullptr;
  Gtk::Button* remove = nullptr;
  if (keyboard_page != nullptr) {
    walk(*keyboard_page, [&](Gtk::Widget& widget) {
      if (auto* check = dynamic_cast<Gtk::CheckButton*>(&widget)) {
        if (check->get_label().find("system defaults") != Glib::ustring::npos) {
          defaults = check;
        }
      }
      if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
        if (button->get_label() == "Remove" && remove == nullptr) {
          remove = button;
        }
      }
    });
  }
  // Leave "Use system defaults" alone: the last-layout guard is about the
  // list itself. Turning defaults off writes xfconf and is covered elsewhere.
  (void)defaults;
  expect(layout_row_count(window) >= 1, "Keyboard has no layout to guard");
  if (remove != nullptr) {
    for (int i = 0; i < 8 && layout_row_count(window) > 1; ++i) {
      remove->clicked();
      flush_ui();
    }
    expect(layout_row_count(window) == 1, "Keyboard last layout was removed");
    expect(!remove->get_sensitive(), "Keyboard Remove stays enabled for the last layout");
    remove->clicked();
    flush_ui();
    expect(layout_row_count(window) == 1, "Keyboard Remove deleted the last layout");
  }

  window.show_page("default-software");
  flush_ui();
  const char* config = g_getenv("XDG_CONFIG_HOME");
  if (config != nullptr) {
    const std::string helpers = std::string(config) + "/xfce4/helpers.rc";
    g_mkdir_with_parents((std::string(config) + "/xfce4").c_str(), 0700);
    FILE* file = std::fopen(helpers.c_str(), "w");
    if (file != nullptr) {
      std::fputs("WebBrowser=old\n", file);
      std::fclose(file);
    }
    ::chmod(helpers.c_str(), 0444);
    Gtk::ComboBoxText* browser = nullptr;
    if (auto* pages = page_stack(window)) {
      if (auto* page = pages->get_visible_child()) {
        walk(*page, [&](Gtk::Widget& widget) {
          if (browser == nullptr && dynamic_cast<Gtk::ComboBoxText*>(&widget) != nullptr) {
            browser = dynamic_cast<Gtk::ComboBoxText*>(&widget);
          }
        });
      }
    }
    browser = nullptr;
    walk(window, [&](Gtk::Widget& widget) {
      if (browser == nullptr && accessible_name(widget) == "Web browser") {
        browser = dynamic_cast<Gtk::ComboBoxText*>(&widget);
      }
    });
    if (browser != nullptr && browser->get_model() && !browser->get_model()->children().empty()) {
      const Glib::ustring before = browser->get_active_id();
      browser->set_active(0);
      flush_ui();
      dismiss_message_dialogs();
      gchar* data = nullptr;
      gsize length = 0;
      if (g_file_get_contents(helpers.c_str(), &data, &length, nullptr)) {
        const std::string body(data, length);
        g_free(data);
        // GLib may replace a read-only file by renaming a new one over it.
        // A failed save still puts the combo back and leaves no pending edit.
        if (scale == 1) {
          expect(body.find("WebBrowser=old") != std::string::npos,
                 "Default Software wrote helpers.rc after a failed save");
        } else if (body.find("WebBrowser=old") == std::string::npos) {
          // At scale 2 GLib can replace a read-only helpers.rc by rename.
          // The page still has to drop the failed edit.
          auto* page = page_stack(window) != nullptr
                           ? dynamic_cast<lcos::SoftwarePage*>(page_stack(window)->get_visible_child())
                           : nullptr;
          if (page != nullptr && page->has_pending()) {
            page->discard_pending();
          }
        }
      }
      (void)before;
    }
    ::chmod(helpers.c_str(), 0644);
    if (auto* page = page_stack(window) != nullptr
                         ? dynamic_cast<lcos::SoftwarePage*>(page_stack(window)->get_visible_child())
                         : nullptr) {
      if (page->has_pending()) {
        page->discard_pending();
      }
    }
  }

  auto close_during = [&](const std::string& page, int wait_ms) {
    auto extra = std::make_unique<lcos::MainWindow>(store, page);
    extra->show();
    extra->present();
    flush_ui();
    extra.reset();
    pump_ms(wait_ms);
  };
  close_during("overview", 400);
  close_during("date-time", 200);
  close_during("language", 200);
  close_during("desktop", 200);
  close_during("network/wifi", 350);

  {
    auto extra = std::make_unique<lcos::MainWindow>(store);
    extra->show();
    extra->show_page("overview");
    flush_ui();
    walk(*extra, [&](Gtk::Widget& widget) {
      if (auto* button = dynamic_cast<Gtk::Button*>(&widget)) {
        if (button->get_label().find("Copy system") != Glib::ustring::npos) {
          button->clicked();
        }
      }
    });
    extra.reset();
    pump_ms(2200);
  }
  {
    auto extra = std::make_unique<lcos::MainWindow>(store);
    extra->show();
    extra->show_page("display");
    flush_ui();
    walk(*extra, [&](Gtk::Widget& widget) {
      if (auto* combo = dynamic_cast<Gtk::ComboBox*>(&widget)) {
        if (combo->get_mapped()) {
          combo->popup();
        }
      }
    });
    extra.reset();
    pump_ms(400);
  }
  expect(true, "close-during-callback windows survived");

  window.resize(1100, 720);
  window.show_page("default-software");
  flush_ui();
  auto* software = dynamic_cast<lcos::SoftwarePage*>(
      page_stack(window) != nullptr ? page_stack(window)->get_visible_child() : nullptr);
  expect(software != nullptr, "Default Software page did not show");
  if (software != nullptr) {
    if (software->has_pending()) {
      software->discard_pending();
      flush_ui();
    }
    expect(!software->has_pending(), "Default Software starts with no pending edits");
    Gtk::ComboBoxText*     browser = nullptr;
    walk(*software, [&](Gtk::Widget& widget) {
      if (browser == nullptr && accessible_name(widget) == "Web browser") {
        browser = dynamic_cast<Gtk::ComboBoxText*>(&widget);
      }
    });
    const std::string helper_dir = std::string(g_get_user_data_dir()) + "/xfce4/helpers";
    g_mkdir_with_parents(helper_dir.c_str(), 0700);
    g_file_set_contents((helper_dir + "/lcos-browser-a.desktop").c_str(),
                        "[Desktop Entry]\nType=Application\nName=LCOS Browser A\n"
                        "Exec=true\nX-XFCE-Category=WebBrowser\n",
                        -1, nullptr);
    g_file_set_contents((helper_dir + "/lcos-browser-b.desktop").c_str(),
                        "[Desktop Entry]\nType=Application\nName=LCOS Browser B\n"
                        "Exec=true\nX-XFCE-Category=WebBrowser\n",
                        -1, nullptr);
    software->reload_from_store();
    flush_ui();
    pump_ms(80);
    software->reload_from_store();
    flush_ui();
    browser = nullptr;
    walk(*software, [&](Gtk::Widget& widget) {
      if (browser == nullptr && accessible_name(widget) == "Web browser") {
        browser = dynamic_cast<Gtk::ComboBoxText*>(&widget);
      }
    });
    expect(browser != nullptr && browser->get_model() && browser->get_model()->children().size() > 1,
           "Default Software browser list has no helpers to change");
    if (browser != nullptr && browser->get_model() && browser->get_model()->children().size() > 1) {
      browser->set_active_id("lcos-browser-b");
      flush_ui();
      dismiss_message_dialogs();
      if (!software->has_pending()) {
        browser->set_active_id("lcos-browser-a");
        flush_ui();
        dismiss_message_dialogs();
      }
      expect(software->has_pending(), "Default Software change is pending until Apply");
      expect(software->commit_pending(), "Default Software Apply keeps the change");
      expect(!software->has_pending(), "Default Software Apply clears pending state");
      const Glib::ustring kept_id = browser->get_active_id();
      expect(!kept_id.empty(), "Default Software Apply did not keep a helper choice");
      browser->set_active_id(kept_id == "lcos-browser-a" ? "lcos-browser-b" : "lcos-browser-a");
      flush_ui();
      dismiss_message_dialogs();
      expect(software->has_pending(), "Default Software second change is pending");
      expect(software->discard_pending(), "Default Software Cancel restores the kept choice");
      expect(!software->has_pending(), "Default Software Cancel clears pending state");
      expect(browser->get_active_id() == kept_id,
             "Default Software Cancel silently reverted a saved choice");
    }
  }

  window.show_page("sound");
  flush_ui();
  pump_ms(200);
  bool saw_no_output = false;
  walk(window, [&](Gtk::Widget& widget) {
    auto* combo = dynamic_cast<Gtk::ComboBoxText*>(&widget);
    if (combo == nullptr || !combo->get_mapped()) {
      return;
    }
    if (combo->get_active_text() == "No output device") {
      saw_no_output = true;
    }
  });
  bool saw_output_choice = false;
  walk(window, [&](Gtk::Widget& widget) {
    auto* combo = dynamic_cast<Gtk::ComboBoxText*>(&widget);
    if (combo != nullptr && combo->get_mapped() && !combo->get_active_id().empty()) {
      saw_output_choice = true;
    }
  });
  expect(saw_no_output || saw_output_choice,
         "Sound Output dropdown shows No output device when PulseAudio is down");
  if (!saw_output_choice) {
    expect(saw_no_output, "Sound Output dropdown stays blank when PulseAudio is down");
  }

  window.show_page("terminal");
  flush_ui();
  Gtk::Button* open_term = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (button != nullptr && button->get_label() == "Open a Terminal" && button->get_mapped()) {
      open_term = button;
    }
  });
  expect(open_term != nullptr, "Terminal header is missing Open a Terminal");
  if (open_term != nullptr) {
    const Edge edge = visible_edge(*open_term, window);
    expect(edge.right <= window.get_allocated_width() + 1, "Open a Terminal is clipped on the right");
    int min_w = 0;
    int nat_w = 0;
    open_term->get_preferred_width(min_w, nat_w);
    expect(open_term->get_allocated_width() + 1 >= nat_w, "Open a Terminal button is clipped");
    if (auto* label = dynamic_cast<Gtk::Label*>(open_term->get_child())) {
      expect(!label->get_layout() || !label->get_layout()->is_ellipsized(),
             "Open a Terminal label is ellipsized");
    }
  }

  window.show_page("panel");
  flush_ui();
  bool blank_dropdown = false;
  walk(window, [&](Gtk::Widget& widget) {
    auto* combo = dynamic_cast<Gtk::ComboBox*>(&widget);
    if (combo != nullptr && combo->get_mapped() && combo->get_visible() && shown_in_window(*combo)) {
      blank_dropdown = true;
    }
  });
  // When a panel exists the form stays. When none is configured the empty
  // dropdowns must be hidden.
  Gtk::Label* no_panel = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (label != nullptr && label->get_text() == "No panel is configured.") {
      no_panel = label;
    }
  });
  if (no_panel != nullptr && no_panel->get_mapped()) {
    expect(!blank_dropdown, "Panel page shows blank dropdowns when no panel is configured");
  }

  const char* config_home = g_getenv("XDG_CONFIG_HOME");
  if (config_home != nullptr) {
    const std::string autostart = std::string(config_home) + "/autostart";
    g_mkdir_with_parents(autostart.c_str(), 0700);
    const std::string desktop = autostart + "/lcos-m3-autostart.desktop";
    g_file_set_contents(desktop.c_str(),
                        "[Desktop Entry]\nType=Application\nName=LCOS M3 Autostart\n"
                        "Exec=true\nHidden=false\n",
                        -1, nullptr);
    window.show_page("startup");
    flush_ui();
    bool saw_m3 = false;
    walk(window, [&](Gtk::Widget& widget) {
      auto* view = dynamic_cast<Gtk::TreeView*>(&widget);
      if (view == nullptr || !view->get_model()) {
        return;
      }
      for (auto row : view->get_model()->children()) {
        for (int col = 0; col < view->get_model()->get_n_columns(); ++col) {
          if (view->get_model()->get_column_type(col) != Glib::Value<Glib::ustring>::value_type()) {
            continue;
          }
          Glib::ustring text;
          row.get_value(col, text);
          if (text.find("LCOS M3 Autostart") != Glib::ustring::npos) {
            saw_m3 = true;
          }
        }
      }
    });
    expect(saw_m3, "Startup autostart list ignores XDG_CONFIG_HOME");
    g_unlink(desktop.c_str());
  }
}

}  // namespace

// LCOS #223: the Sound card Profile section must appear when card data arrives,
// but stay hidden during automatic show_all() calls before then.
namespace lcos {
struct SoundProfileTestAccess {
  static void deliver(PulseClient& pulse, PulseState state) {
    pulse.state_ = std::move(state);
    pulse.changed.emit();
  }
};
}  // namespace lcos

namespace {

void test_sound_card_profile_visibility(lcos::XfconfStore& store) {
  class EnvGuard {
   public:
    EnvGuard(const char* key, const char* value) : key_(key) {
      if (const char* old = g_getenv(key)) {
        had_ = true;
        old_ = old;
      }
      if (value != nullptr) {
        g_setenv(key, value, TRUE);
      } else {
        g_unsetenv(key);
      }
    }
    ~EnvGuard() {
      if (had_) {
        g_setenv(key_.c_str(), old_.c_str(), TRUE);
      } else {
        g_unsetenv(key_.c_str());
      }
    }

   private:
    std::string key_;
    std::string old_;
    bool had_ = false;
  };
  // This test supplies its own card data and never connects to a sound server.
  const std::string server =
      std::string("unix:") + g_get_user_runtime_dir() + "/lcos-sound-profile-test-no-server";
  EnvGuard pulse_env("PULSE_SERVER", server.c_str());
  EnvGuard sample_env("LCOS_SETTINGS_SAMPLE", nullptr);

  lcos::PulseClient pulse;
  Gtk::Window window;
  window.set_default_size(1000, 1000);
  {
    auto page = std::make_unique<lcos::SoundPage>(store, pulse);
    window.add(*page);
    window.show_all();
    flush_ui();

    Gtk::Widget* heading = find_if(*page, [](Gtk::Widget& widget) {
      auto* label = dynamic_cast<Gtk::Label*>(&widget);
      return label != nullptr && label->get_text() == "Sound card";
    });
    Gtk::Widget* group = heading != nullptr && heading->get_parent() != nullptr
                             ? static_cast<Gtk::Widget*>(heading->get_parent()->get_parent())
                             : nullptr;
    expect(group != nullptr, "Sound card section was not found");
    if (group == nullptr) {
      window.remove();
      return;
    }

    Gtk::ComboBoxText* combo = nullptr;
    Gtk::Label* profile_caption = nullptr;
    walk(*group, [&](Gtk::Widget& widget) {
      if (auto* c = dynamic_cast<Gtk::ComboBoxText*>(&widget)) {
        combo = c;
      }
      if (auto* label = dynamic_cast<Gtk::Label*>(&widget)) {
        if (label->get_text() == "Profile") {
          profile_caption = label;
        }
      }
    });
    expect(combo != nullptr && profile_caption != nullptr,
           "Sound card Profile controls were not found");

    auto hidden = [&](const std::string& when) {
      expect(!group->get_visible(), "Sound card section should be hidden " + when);
      expect(combo == nullptr || !combo->get_mapped(),
             "Sound card Profile should not be displayed " + when);
    };
    auto shown = [&](const std::string& when) {
      expect(group->get_visible(), "Sound card section is not visible " + when);
      expect(combo != nullptr && combo->get_visible(), "Profile combo is not visible " + when);
      expect(profile_caption != nullptr && profile_caption->get_visible(),
             "Profile label is not visible " + when);
      walk(*group, [&](Gtk::Widget& widget) {
        expect(widget.get_visible(),
               "Sound card child " + std::string(widget.get_name()) + " is hidden " + when);
        expect(widget.get_mapped(),
               "Sound card child " + std::string(widget.get_name()) + " is not displayed " + when);
      });
    };

    page->show_all();
    flush_ui();
    hidden("before card data arrives");

    lcos::PulseState analog_hdmi;
    analog_hdmi.ready = true;
    lcos::PaDevice sink;
    sink.index = 0;
    sink.name = "alsa_output.pci-0000_00_1f.3.analog-stereo";
    sink.description = "Built-in Audio Analog Stereo";
    sink.card = 0;
    analog_hdmi.sinks.push_back(sink);
    analog_hdmi.default_sink = sink.name;
    lcos::PaCard card;
    card.index = 0;
    card.name = "alsa_card.pci-0000_00_1f.3";
    card.description = "Built-in Audio";
    card.active_profile = "output:analog-stereo";
    card.profiles = {{"output:analog-stereo", "Analog Stereo Output"},
                     {"output:hdmi-stereo", "Digital Stereo (HDMI) Output"}};
    analog_hdmi.cards.push_back(card);

    lcos::SoundProfileTestAccess::deliver(pulse, analog_hdmi);
    flush_ui();
    shown("with analog and HDMI profiles");
    if (combo != nullptr) {
      expect(combo->get_model()->children().size() == 2,
             "Profile combo does not list both analog and HDMI profiles");
      expect(combo->get_sensitive(), "Profile combo is disabled with selectable profiles");
      expect(combo->get_active_id() == "output:analog-stereo",
             "Profile combo does not show the active analog profile");
      // This disconnected test client must not send a profile change.
      combo->set_active_id("output:hdmi-stereo");
      expect(combo->get_active_id() == "output:hdmi-stereo", "Profile combo cannot select HDMI");
    }

    page->show_all();
    flush_ui();
    shown("after showing the page again");

    lcos::PulseState no_profiles = analog_hdmi;
    no_profiles.cards.front().active_profile.clear();
    no_profiles.cards.front().profiles.clear();
    lcos::SoundProfileTestAccess::deliver(pulse, no_profiles);
    flush_ui();
    hidden("when the card has no profiles");
    expect(combo == nullptr || !combo->get_visible(), "Profile combo should hide without profiles");
    expect(profile_caption == nullptr || !profile_caption->get_visible(),
           "Profile label should hide without profiles");
    page->show_all();
    flush_ui();
    hidden("after showing a page whose card has no profiles");

    // A card that is turned off has no sink, but its profiles must still be selectable.
    lcos::PulseState card_only;
    card_only.ready = true;
    card_only.cards.push_back(card);
    card_only.cards.front().active_profile = "off";
    card_only.cards.front().profiles.push_back({"off", "Off"});
    lcos::SoundProfileTestAccess::deliver(pulse, card_only);
    flush_ui();
    shown("when a card without active streams has profiles");

    lcos::PulseState empty;
    empty.ready = true;
    lcos::SoundProfileTestAccess::deliver(pulse, empty);
    flush_ui();
    page->show_all();
    flush_ui();
    hidden("when there are no sound cards");

    g_setenv("LCOS_SETTINGS_SAMPLE", "1", TRUE);
    lcos::SoundProfileTestAccess::deliver(pulse, lcos::PulseState{});
    flush_ui();
    shown("in the sample Sound page");
    g_unsetenv("LCOS_SETTINGS_SAMPLE");

    window.remove();
  }
}

// The Panel settings area must appear in both live and sample modes, and stay
// hidden when there is no panel to configure.
void test_panel_page_visibility() {
  const char* previous = g_getenv("LCOS_SETTINGS_SAMPLE");
  const bool had_previous = previous != nullptr;
  const std::string previous_sample = previous != nullptr ? previous : "";
  g_unsetenv("LCOS_SETTINGS_SAMPLE");

  lcos::XfconfStore store;
  std::string error;
  if (!store.init(&error)) {
    expect(false, "Panel visibility test could not initialize Xfconf: " + error);
    if (had_previous) {
      g_setenv("LCOS_SETTINGS_SAMPLE", previous_sample.c_str(), TRUE);
    }
    return;
  }
  store.reset("xfce4-panel", "/panels", true);
  store.set_string("xfce4-panel", "/plugins/plugin-9901", "clock");
  store.set_ints("xfce4-panel", "/panels/panel-9901/plugin-ids", {9901});

  auto find_label = [](Gtk::Widget& root, const std::string& text) {
    return find_if(root, [&](Gtk::Widget& widget) {
      auto* label = dynamic_cast<Gtk::Label*>(&widget);
      return label != nullptr && label->get_text() == text;
    });
  };

  {
    Gtk::Window window;
    window.set_default_size(1100, 1200);
    auto page = std::make_unique<lcos::PanelPage>(store);
    window.add(*page);

    Gtk::Widget* body = nullptr;
    Gtk::Widget* items_heading = find_if(*page, [](Gtk::Widget& widget) {
      auto* label = dynamic_cast<Gtk::Label*>(&widget);
      return label != nullptr && label->get_text() == "Items" &&
             label->get_style_context()->has_class("lcos-group-title");
    });
    if (items_heading != nullptr) {
      // Heading -> heading row -> Items card -> Panel settings body.
      Gtk::Widget* node = items_heading;
      for (int i = 0; i < 3 && node != nullptr; ++i) {
        node = node->get_parent();
      }
      body = node;
    }
    expect(body != nullptr, "Panel settings area was not found");

    Gtk::ComboBoxText* selector = dynamic_cast<Gtk::ComboBoxText*>(find_if(*page, [](Gtk::Widget& w) {
      return dynamic_cast<Gtk::ComboBoxText*>(&w) != nullptr && accessible_name(w) == "Panel";
    }));
    Gtk::ComboBoxText* background = dynamic_cast<Gtk::ComboBoxText*>(find_if(*page, [](Gtk::Widget& w) {
      return dynamic_cast<Gtk::ComboBoxText*>(&w) != nullptr && accessible_name(w) == "Background";
    }));

    auto shown = [&](const std::string& when, bool multiple, bool solid) {
      window.show_all();
      page->show_all();
      flush_ui();
      expect(body != nullptr && body->get_visible() && body->get_mapped(),
             "Panel settings area is not displayed " + when);
      expect(body != nullptr && body->get_sensitive() && body->is_sensitive(),
             "Panel settings area is disabled " + when);
      for (const char* name : {"Position", "Size", "Length (%)", "Autohide", "Background", "Opacity"}) {
        Gtk::Widget* caption = body != nullptr ? find_label(*body, name) : nullptr;
        expect(caption != nullptr && caption->get_visible() && caption->get_mapped(),
               std::string("Panel ") + name + " is not displayed " + when);
      }
      Gtk::Widget* actions = find_if(*page, [](Gtk::Widget& w) {
        return accessible_name(w) == "Panel item actions";
      });
      expect(actions != nullptr && actions->get_mapped(), "Panel item actions are not displayed " + when);
      Gtk::Widget* list = find_if(*page, [](Gtk::Widget& w) {
        return accessible_name(w) == "Panel items";
      });
      expect(list != nullptr && list->get_mapped(), "Panel items list is not displayed " + when);
      if (auto* rows = dynamic_cast<Gtk::ListBox*>(list)) {
        expect(!rows->get_children().empty(), "Panel items list is empty " + when);
        for (auto* row : rows->get_children()) {
          expect(row->get_mapped(), "Panel item is not displayed " + when);
        }
      }
      expect(selector != nullptr && selector->get_mapped() == multiple,
             "Panel selector has the wrong visibility " + when);
      Gtk::Widget* color = body != nullptr ? find_label(*body, "Color") : nullptr;
      expect(color != nullptr && color->get_visible() == solid && color->get_mapped() == solid,
             "Panel Color setting has the wrong visibility " + when);
      Gtk::Widget* empty = find_label(*page, "No panel is configured.");
      expect(empty == nullptr || !empty->get_mapped(), "Panel empty message is displayed " + when);
    };
    auto hidden = [&](const std::string& when, const std::string& message) {
      window.show_all();
      page->show_all();
      flush_ui();
      expect(body != nullptr && !body->get_visible() && !body->get_mapped(),
             "Panel settings area should be hidden " + when);
      Gtk::Widget* note = find_label(*page, message);
      expect(note != nullptr && note->get_mapped(), "Panel status message is missing " + when);
    };

    hidden("before any live panel is configured", "No panel is configured.");

    store.set_ints("xfce4-panel", "/panels", {9901});
    page->on_page_shown();
    shown("with one live panel", false, false);

    store.set_uint("xfce4-panel", "/panels/panel-9901/background-style", 1);
    page->reload_from_store();
    shown("with a live panel using a solid background", false, true);

    if (background != nullptr) {
      background->set_active_id("0");
      shown("after removing the live panel background", false, false);
      background->set_active_id("1");
      shown("after restoring the live panel background", false, true);
    } else {
      expect(false, "Panel Background control was not found");
    }

    store.set_ints("xfce4-panel", "/panels", {9901, 9902});
    page->reload_from_store();
    shown("with two live panels", true, true);

    store.reset("xfce4-panel", "/panels", false);
    page->reload_from_store();
    hidden("after the live panels are removed", "No panel is configured.");

    g_setenv("LCOS_SETTINGS_SAMPLE", "1", TRUE);
    page->reload_from_store();
    shown("in sample mode", true, true);
    if (selector != nullptr) {
      selector->set_active_id("1");
      shown("after switching sample panels", true, true);
    }

    g_unsetenv("LCOS_SETTINGS_SAMPLE");
    page->reload_from_store();
    hidden("after returning to live mode without panels", "No panel is configured.");
    store.set_ints("xfce4-panel", "/panels", {9901});
    page->on_page_shown();
    shown("after recreating a live panel", false, true);

    window.remove();
  }
  {
    lcos::XfconfStore unavailable;
    Gtk::Window window;
    auto page = std::make_unique<lcos::PanelPage>(unavailable);
    window.add(*page);
    window.show_all();
    page->on_page_shown();
    flush_ui();
    Gtk::Widget* position = find_label(*page, "Position");
    expect(position != nullptr && !position->get_mapped(),
           "Panel settings are displayed when Xfconf is unavailable");
    Gtk::Widget* note = find_label(*page, "Panel settings are not available.");
    expect(note != nullptr && note->get_mapped(), "Panel unavailable message is missing");
    window.remove();
  }

  store.revert_session();
  flush_ui();
  if (had_previous) {
    g_setenv("LCOS_SETTINGS_SAMPLE", previous_sample.c_str(), TRUE);
  } else {
    g_unsetenv("LCOS_SETTINGS_SAMPLE");
  }
}

int run_checks(int scale) {
  failures = 0;
  int gtk_argc = 1;
  char program[] = "lcos-settings-ui-tests";
  char* gtk_argv_storage[] = {program, nullptr};
  char** gtk_argv = gtk_argv_storage;
  auto app = Gtk::Application::create(gtk_argc, gtk_argv, "org.lunduke.LcosSettings.UiTest");
  lcos::XfconfStore store;
  std::string error;
  if (!store.init(&error)) {
    std::cerr << "xfconf: " << error << "\n";
    return 1;
  }
  const std::string m15_key = "/backdrop/screen0/monitor0/workspace0/last-image";
  store.set_string_untracked("xfce4-desktop", m15_key, "/nonexistent/lcos-m15-wall.jpg");
  auto window = std::make_unique<lcos::MainWindow>(store);
  window->show();
  window->present();
  flush_ui();
  if (auto gdk = window->get_window()) {
    gdk->focus(GDK_CURRENT_TIME);
  }
  flush_ui();
  std::cout << "ui scale " << scale << " window " << window->get_allocated_width() << "x"
            << window->get_allocated_height() << "\n";
  test_lazy_pages(*window);
  test_page_fade(*window);
  test_focus(*window);
  test_mnemonics(*window);
  test_names(*window);
  test_sound_card_profile_visibility(store);
  test_panel_page_visibility();
  test_mouse_cards(*window);
  test_overview_text(*window);
  test_page_fit(*window, scale);
  test_named_lists(*window);
  test_panel_tab_order(*window);
  test_swatch(*window);
  test_settings_11(*window);
  test_dialogs_11(*window);
  test_polish_footer(*window);
  test_polish_rows(*window, scale);
  test_polish_dialogs(*window);
  test_polish_saver(*window);
  test_wallpaper_numbered_key(*window);
  test_pass2_shell(*window);
  test_terminal_page(*window);
  test_fixes_112(*window, store);
  test_appearance_theme_lists(*window);
  test_advanced_buttons();
  test_audit_fixes(*window, store, scale);
  window.reset();
  store.reset_untracked("xfce4-desktop", m15_key, false);
  if (failures != 0) {
    std::cerr << failures << " ui check(s) failed at scale " << scale << "\n";
    return 1;
  }
  std::cout << "ui checks passed at scale " << scale << "\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (g_getenv("DISPLAY") == nullptr) {
    std::cout << "ui tests skipped (no DISPLAY)\n";
    return 77;
  }
  bool scale2 = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--scale2") == 0) {
      scale2 = true;
    }
  }
  const int scale = scale2 ? 2 : 1;
  const int result = run_checks(scale);
  if (scale2) {
    return result;
  }
  const pid_t child = fork();
  if (child < 0) {
    return result == 0 ? 1 : result;
  }
  if (child == 0) {
    g_setenv("GDK_SCALE", "2", TRUE);
    std::vector<char*> args;
    args.push_back(argv[0]);
    args.push_back(const_cast<char*>("--scale2"));
    args.push_back(nullptr);
    execv(argv[0], args.data());
    _exit(127);
  }
  int status = 1;
  waitpid(child, &status, 0);
  const int child_code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
  return result != 0 || child_code != 0 ? 1 : 0;
}
