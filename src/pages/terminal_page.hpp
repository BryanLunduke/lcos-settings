// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_TERMINAL_PAGE_HPP
#define LCOS_TERMINAL_PAGE_HPP

#include "logic/terminal_settings.hpp"
#include "pages/settings_page.hpp"

#include <giomm/filemonitor.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/entry.h>
#include <gtkmm/expander.h>
#include <gtkmm/flowbox.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/popover.h>
#include <gtkmm/scale.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/sizegroup.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/switch.h>

#include <functional>
#include <string>
#include <vector>

namespace lcos {

class PreviewPicture;

// Look and Feel > Terminal: Lunduke Terminal's [terminal] settings in
// ~/.config/lunduke-terminal/settings.ini. A live page: every control writes
// the file at once, and new Terminal windows read it.
class TerminalPage : public SettingsPage {
 public:
  TerminalPage();
  ~TerminalPage() override;

  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Terminal";
  static constexpr const char* kSummary =
      "How Lunduke Terminal looks and behaves. New Terminal windows use these settings.";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  Gtk::Widget* header_action() override { return &open_button_; }
  void on_page_shown() override;
  void reload_from_store() override { load(); }
  // A change still waiting in the 300 ms save delay is written when the
  // page is hidden, shown again, reloaded, or before Open a Terminal
  // (review M2).
  void on_unmap() override;
  int screenshot_count() const override { return 2; }
  void prepare_screenshot(int index) override;
  std::string screenshot_suffix(int index) const override { return index == 0 ? "top" : "bottom"; }

  // Test hooks.
  const std::string& settings_path() const { return path_; }
  bool save_pending() const { return save_timer_.connected(); }
  // Lunduke Terminal is only Recommended: without it Open a Terminal is
  // turned off and says why. The test can point it at another program.
  void set_terminal_program(const std::string& program);
  void set_settings_path(const std::string& path);

 private:
  struct Choice {
    Gtk::Box* box = nullptr;
    std::vector<std::string> ids;
    std::vector<Gtk::Button*> buttons;
  };
  struct LookCard {
    std::string id;
    Gtk::Button* button = nullptr;
    Gtk::Label* pill = nullptr;
    Gtk::Widget* check = nullptr;
  };
  struct FontCard {
    std::string family;  // empty: the look's own font
    Gtk::Button* button = nullptr;
    Gtk::Label* sample = nullptr;
    Gtk::Label* big = nullptr;
    Gtk::Widget* check = nullptr;
    bool installed = true;
  };

  Choice make_choice(const Glib::ustring& name, const std::vector<std::pair<std::string, Glib::ustring>>& items,
                     std::function<void(const std::string&)> picked);
  void set_choice(Choice& choice, const std::string& id);
  void add_row(Gtk::Grid& grid, int& row, const Glib::ustring& caption, const Glib::ustring& help,
               Gtk::Widget& control, Gtk::Label* note = nullptr);
  Gtk::Widget* build_monitor_card();
  Gtk::Widget* build_screen_card();
  Gtk::Widget* build_text_card();
  Gtk::Widget* build_behavior_card();
  Gtk::Widget* build_advanced();
  void rebuild_more_looks();

  void load();
  void refresh();
  void refresh_look();
  void save_now();
  void save_soon();
  void flush_pending_save();
  void update_open_button();
  std::string terminal_program_ = "lunduke-terminal";
  void set_profile(const std::string& id);
  void on_file_changed(const Glib::RefPtr<Gio::File>&, const Glib::RefPtr<Gio::File>&, Gio::FileMonitorEvent event);
  std::string current_profile() const;
  std::string preview_file(const std::string& kind, const std::string& look, int level) const;
  void update_preview();

  TerminalSettings settings_;
  std::string path_;
  std::string last_written_;
  bool readable_ = true;
  int freeze_ = 0;
  sigc::connection save_timer_;
  Glib::RefPtr<Gio::FileMonitor> monitor_;
  std::string preview_dir_;
  Glib::RefPtr<Gtk::SizeGroup> captions_;

  Gtk::Button open_button_;
  Gtk::ScrolledWindow* scroll_ = nullptr;
  Gtk::Label* error_note_ = nullptr;

  PreviewPicture* preview_ = nullptr;
  Gtk::Label* preview_caption_ = nullptr;
  std::vector<LookCard> monitor_cards_;
  Gtk::MenuButton more_button_;
  Gtk::Popover more_popover_;
  Gtk::FlowBox more_flow_;
  Gtk::Label* more_title_ = nullptr;
  Gtk::Label* more_detail_ = nullptr;
  Gtk::Label* more_pill_ = nullptr;
  std::vector<LookCard> more_cards_;

  Gtk::Scale strength_;
  Gtk::Label* strength_value_ = nullptr;
  Gtk::Button* strength_cards_[3] = {nullptr, nullptr, nullptr};
  PreviewPicture* strength_images_[3] = {nullptr, nullptr, nullptr};

  Choice quality_;
  Choice frame_;
  Gtk::Label* frame_note_ = nullptr;
  Gtk::Switch animation_;

  Gtk::FlowBox font_flow_;
  std::vector<FontCard> font_cards_;
  Gtk::SpinButton size_;
  Gtk::Label* size_note_ = nullptr;
  Gtk::Button* size_reset_ = nullptr;
  bool size_clearing_ = false;
  Choice cursor_;
  Gtk::Switch blink_;

  Choice history_;
  Gtk::Label* history_note_ = nullptr;
  Choice scrollbar_;
  Gtk::Switch menubar_;
  Gtk::Switch paste_;
  Choice on_exit_;
  Gtk::CheckButton bell_visual_;
  Gtk::CheckButton bell_urgent_;
  Gtk::CheckButton bell_audible_;

  Gtk::Expander advanced_;
  Gtk::ComboBoxText renderer_;
  Gtk::SpinButton effects_fps_;
  Gtk::SpinButton max_fps_;
  Gtk::SpinButton cpu_budget_;
  Gtk::SpinButton threads_;
  Gtk::CheckButton pause_unfocused_;
  Gtk::CheckButton login_shell_;
  Gtk::Entry cwd_;
  Gtk::Entry word_chars_;
};

}  // namespace lcos

#endif
