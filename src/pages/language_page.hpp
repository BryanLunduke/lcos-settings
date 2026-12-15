// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LANGUAGE_PAGE_HPP
#define LCOS_LANGUAGE_PAGE_HPP

#include "backends/priv_client.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/button.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/label.h>
#include <gtkmm/spinner.h>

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
  void on_page_shown() override;
  void reload_from_store() override { load(); }

 private:
  void load();
  void show_matching(const Glib::ustring& query);
  void apply();
  void tell(const std::string& message);
  struct LocaleChoice {
    std::string name;
    bool generated = false;
  };

  void fill(Gtk::ComboBoxText& combo, bool same_as_language);
  bool needs_generation(const std::string& name) const;
  void set_busy(bool busy, const std::string& message);

  PrivSession& session_;
  Gtk::Window& parent_;
  int freeze_ = 0;
  std::string pinned_language_;
  bool busy_ = false;
  std::vector<LocaleChoice> locales_;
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
