// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LANGUAGE_PAGE_HPP
#define LCOS_LANGUAGE_PAGE_HPP

#include "backends/priv_client.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/button.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/label.h>
#include <gtkmm/spinner.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace lcos {

class LanguagePage : public SettingsPage {
 public:
  LanguagePage(PrivSession& session, Gtk::Window& parent);

  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Language";
  static constexpr const char* kSummary =
      "Language and the way dates, numbers, and currency are written.";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  ~LanguagePage() override;
  void on_page_shown() override;
  void reload_from_store() override { load(); }
  // Test hook: true while the locale list is still being read or filled.
  bool loading() const { return loading_; }

 private:
  void load();
  void show_matching(const Glib::ustring& query);
  void apply();
  void tell(const std::string& message);
  struct LocaleChoice {
    std::string name;
    bool generated = false;
    // "German (Germany)" and "German (Germany)  —  de_DE.UTF-8", worked
    // out off the main thread.
    std::string pretty;
    std::string label;
  };
  // What load() reads: run on a worker thread (locale -a, SUPPORTED,
  // /etc/default/locale), then put into the combos a slice at a time so a
  // first visit no longer stops the window for seconds (TEST-PASS L3).
  struct LocaleData {
    std::vector<LocaleChoice> locales;
    std::map<std::string, std::string> values;
  };
  static LocaleData read_locale_data();
  void poll_load();
  bool fill_step();
  void finish_load();
  void set_loading(bool on);

  void fill(Gtk::ComboBoxText& combo, bool same_as_language);
  bool needs_generation(const std::string& name) const;
  void set_busy(bool busy, const std::string& message);

  PrivSession& session_;
  Gtk::Window& parent_;
  int freeze_ = 0;
  std::string pinned_language_;
  bool busy_ = false;
  std::vector<LocaleChoice> locales_;
  std::map<std::string, std::string> values_;
  struct LoadJob {
    std::atomic<bool> alive{true};
    std::mutex mu;
    bool ready = false;
    LocaleData data;
  };
  std::shared_ptr<LoadJob> load_job_;
  std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
  sigc::connection load_poll_;
  sigc::connection fill_idle_;
  std::size_t fill_next_ = 0;
  bool loading_ = false;
  Gtk::Widget* find_ = nullptr;
  bool reload_again_ = false;
  std::string listed_key_;
  Gtk::Label* status_ = nullptr;
  Gtk::Spinner* spinner_ = nullptr;
  Gtk::Button* cancel_locale_ = nullptr;
  Gtk::ComboBoxText language_;
  Gtk::ComboBoxText dates_;
  Gtk::ComboBoxText numbers_;
  Gtk::ComboBoxText currency_;
};

}  // namespace lcos

#endif
