// SPDX-License-Identifier: GPL-3.0-or-later
// Drives the Command Center window: keyboard focus, mnemonics, and whether
// every page fits the window at scale 1 and at scale 2 on a 1920×1200 screen.

#include "backends/xfconf_store.hpp"
#include "main_window.hpp"
#include "ui_util.hpp"

#include <gdk/gdkkeysyms.h>
#include <gtk/gtk.h>
#include <gtkmm/application.h>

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
#include <sys/wait.h>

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
    "window-tweaks",   "notifications", "panel",        "display",
    "sound",           "printers",   "power",           "keyboard",
    "mouse",           "removable-media", "network",    "bluetooth",
    "date-time",       "language",   "users",           "startup",
    "default-software", "accessibility"};

void test_focus(lcos::MainWindow& window) {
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

  // Clicking another row moves focus onto it.
  Gtk::ListBoxRow* other = nullptr;
  walk(*sidebar, [&](Gtk::Widget& widget) {
    auto* row = dynamic_cast<Gtk::ListBoxRow*>(&widget);
    if (other == nullptr && row != nullptr && row != at_home && row->get_selectable() && row->get_visible()) {
      other = row;
    }
  });
  expect(other != nullptr, "no second sidebar row to click");
  if (other != nullptr && other->get_window()) {
    GdkEvent* press = gdk_event_new(GDK_BUTTON_PRESS);
    press->button.window = other->get_window()->gobj();
    g_object_ref(press->button.window);
    press->button.button = 1;
    press->button.time = GDK_CURRENT_TIME;
    press->button.send_event = TRUE;
    gtk_widget_event(GTK_WIDGET(other->gobj()), press);
    gdk_event_free(press);
    flush_ui();
    expect(sidebar->get_selected_row() == other, "clicking a row did not select it");
    expect(window.get_focus() == other, "clicking a row left focus in the search box");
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
      if (plain == "OK" || plain == "Cancel" || plain == "Apply") {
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
  for (auto* parent = widget.get_parent(); parent != nullptr && parent != &window; parent = parent->get_parent()) {
    auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent);
    if (scroll == nullptr) {
      continue;
    }
    int sx = 0;
    int sy = 0;
    if (!scroll->translate_coordinates(window, 0, 0, sx, sy)) {
      continue;
    }
    edge.right = std::min(edge.right, sx + scroll->get_allocated_width());
    edge.bottom = std::min(edge.bottom, sy + scroll->get_allocated_height());
  }
  return edge;
}

void test_page_fit(lcos::MainWindow& window, int scale) {
  flush_ui();
  const int window_w = window.get_allocated_width();
  const int window_h = window.get_allocated_height();
  if (scale >= 2) {
    expect(window_w <= 960, "scale 2 window is " + std::to_string(window_w) + " app px wide");
  } else {
    expect(window_w == 1100, "scale 1 window is " + std::to_string(window_w) + " wide");
  }
  auto* pages = page_stack(window);
  expect(pages != nullptr, "page stack was not found for the fit check");
  if (pages == nullptr) {
    return;
  }
  for (const char* id : kPages) {
    window.show_page(id);
    flush_ui();
    auto* page = pages->get_visible_child();
    if (page == nullptr) {
      expect(false, std::string(id) + " did not show");
      continue;
    }
    int minimum = 0;
    int natural = 0;
    page->get_preferred_width(minimum, natural);
    const int room = page->get_allocated_width();
    if (natural > room + 2) {
      expect(false, std::string(id) + " natural width " + std::to_string(natural) + " exceeds the " +
                        std::to_string(room) + " px page");
    }
    walk(*page, [&](Gtk::Widget& widget) {
      if (!widget.get_visible() || !widget.get_realized() || widget.get_allocated_width() <= 0) {
        return;
      }
      const Edge edge = visible_edge(widget, window);
      if (edge.right > window_w + 1 || edge.bottom > window_h + 1) {
        expect(false, std::string(id) + " clips a " + G_OBJECT_TYPE_NAME(widget.gobj()) + " at " +
                          std::to_string(edge.right) + "," + std::to_string(edge.bottom) + " past " +
                          std::to_string(window_w) + "x" + std::to_string(window_h));
      }
    });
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
  test_focus(*window);
  test_mnemonics(*window);
  test_names(*window);
  test_mouse_cards(*window);
  test_overview_text(*window);
  test_page_fit(*window, scale);
  test_swatch(*window);
  window.reset();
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
