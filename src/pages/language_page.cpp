// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/language_page.hpp"
#include "i18n.hpp"

#include "logic/helper_status.hpp"
#include "logic/locales.hpp"
#include "logic/system_model.hpp"
#include "ui_util.hpp"

#include <glib.h>

#include <gdkmm/cursor.h>
#include <gdkmm/window.h>
#include <gtkmm/box.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/searchentry.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <thread>

namespace lcos {
namespace {

std::string read_text(const std::string& path) {
  std::ifstream in(path);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::map<std::string, std::string> locale_file(const std::string& text) {
  std::map<std::string, std::string> values;
  std::string line;
  for (std::size_t i = 0; i <= text.size(); ++i) {
    if (i != text.size() && text[i] != '\n') {
      line.push_back(text[i]);
      continue;
    }
    const auto eq = line.find('=');
    if (!line.empty() && line[0] != '#' && eq != std::string::npos) {
      std::string value = line.substr(eq + 1);
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
      }
      values[line.substr(0, eq)] = value;
    }
    line.clear();
  }
  return values;
}

std::string command_output(const char* program, const char* argument) {
  std::string output;
  gchar* text = nullptr;
  gint status = 0;
  gchar* argv[] = {const_cast<gchar*>(program), const_cast<gchar*>(argument), nullptr};
  if (g_spawn_sync(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, &text, nullptr,
                   &status, nullptr) &&
      text != nullptr) {
    output = text;
  }
  g_free(text);
  return output;
}

}  // namespace

LanguagePage::LanguagePage(PrivSession& session, Gtk::Window& parent)
    : session_(session), parent_(parent) {
  begin_mnemonic_page();
  auto* page = make_vbox(8);
  page->set_border_width(0);
  FormGrid form(160);
  form.add(_("System language"), language_);
  form.add(_("Dates and times"), dates_);
  form.add(_("Numbers"), numbers_);
  form.add(_("Currency"), currency_);
  auto* find = Gtk::manage(new Gtk::SearchEntry());
  find_ = find;
  find->set_placeholder_text(_("Search languages, for example German"));
  find->signal_search_changed().connect([this, find] {
    show_matching(find->get_text().lowercase());
  });
  auto* locale_box = make_vbox(8);
  locale_box->pack_start(*find, Gtk::PACK_SHRINK);
  locale_box->pack_start(form.grid(), Gtk::PACK_SHRINK);
  auto* busy_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  spinner_ = Gtk::manage(new Gtk::Spinner());
  spinner_->set_size_request(16, 16);
  status_ = make_label("");
  status_->set_line_wrap(true);
  cancel_locale_ = Gtk::manage(new Gtk::Button("Stop"));
  busy_row->pack_start(*spinner_, Gtk::PACK_SHRINK);
  busy_row->pack_start(*status_, Gtk::PACK_EXPAND_WIDGET);
  busy_row->pack_start(*cancel_locale_, Gtk::PACK_SHRINK);
  busy_row->set_no_show_all(true);
  busy_row->hide();
  page->pack_start(*busy_row, Gtk::PACK_SHRINK);
  cancel_locale_->signal_clicked().connect([this] {
    if (busy_) {
      session_.cancel();
    }
  });
  auto* preview = make_label("");
  preview->set_line_wrap(true);
  preview->set_hexpand(true);
  preview->set_halign(Gtk::ALIGN_START);
  preview->set_xalign(0);
  preview->get_style_context()->add_class("lcos-dim");
  form.add(_("Sample"), *preview);
  auto* apply_button = Gtk::manage(new Gtk::Button("Set language"));
  apply_button->set_halign(Gtk::ALIGN_START);
  form.add_control(*apply_button);
  page->pack_start(*make_frame(_("Locale"), *locale_box), Gtk::PACK_SHRINK);
  auto* note = make_note(
      "Pick a language by its name, then choose Set language. A language that is not installed yet is "
      "installed first. Keyboard layouts are on the Keyboard page.");
  page->pack_start(*note, Gtk::PACK_SHRINK);
  auto refresh_preview = [this, preview] {
    const std::string code = language_.get_active_id();
    const std::string sample = locale_sample(code);
    if (sample.empty()) {
      preview->set_text(code.empty() ? "" : "Sample appears after this locale is generated.");
    } else {
      preview->set_text(sample);
    }
  };
  language_.signal_changed().connect([this, refresh_preview] {
    if (freeze_ == 0) {
      pinned_language_ = language_.get_active_id();
    }
    refresh_preview();
  });
  pack_start(*make_page_scroll(*page), Gtk::PACK_EXPAND_WIDGET);

  apply_button->signal_clicked().connect([this] { apply(); });
  load();
}

void LanguagePage::show_matching(const Glib::ustring& query) {
  Freeze freeze(freeze_);
  const std::string keep = pinned_language_.empty() ? std::string(language_.get_active_id())
                                                     : pinned_language_;
  language_.remove_all();
  for (const auto& locale : locales_) {
    const Glib::ustring hay = Glib::ustring(locale.pretty + " " + locale.name).lowercase();
    if (!query.empty() && hay.find(query) == Glib::ustring::npos && locale.name != keep) {
      continue;
    }
    language_.append(locale.name, locale.label);
  }
  if (!keep.empty()) {
    language_.set_active_id(keep);
  }
  if (language_.get_active_row_number() < 0 && language_.get_model() &&
      !language_.get_model()->children().empty()) {
    language_.set_active(0);
  }
}

void LanguagePage::fill(Gtk::ComboBoxText& combo, bool same_as_language) {
  combo.remove_all();
  if (same_as_language) {
    combo.append("", _("Same as the system language"));
  }
}

bool LanguagePage::needs_generation(const std::string& name) const {
  if (name.empty() || name == "C" || name == "C.UTF-8" || name == "POSIX") {
    return false;
  }
  for (const auto& locale : locales_) {
    if (locale.name == name) {
      return !locale.generated;
    }
  }
  return true;
}

void LanguagePage::set_busy(bool busy, const std::string& message) {
  busy_ = busy;
  language_.set_sensitive(!busy && !loading_);
  dates_.set_sensitive(!busy && !loading_);
  numbers_.set_sensitive(!busy && !loading_);
  currency_.set_sensitive(!busy && !loading_);
  if (spinner_ != nullptr) {
    if (busy) {
      spinner_->start();
      spinner_->get_parent()->set_no_show_all(false);
      spinner_->get_parent()->show_all();
    } else {
      spinner_->stop();
      spinner_->get_parent()->hide();
    }
  }
  if (status_ != nullptr) {
    status_->set_text(message);
  }
  if (auto window = parent_.get_window()) {
    if (busy) {
      window->set_cursor(Gdk::Cursor::create(window->get_display(), "wait"));
    } else {
      window->set_cursor();
    }
    parent_.queue_draw();
    window->process_updates(true);
  }
  // Paint the status row before pkexec's dialog takes the screen.
  if (busy) {
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
  }
}

LanguagePage::~LanguagePage() {
  if (alive_) {
    alive_->store(false);
  }
  if (busy_) {
    session_.cancel();
  }
  load_poll_.disconnect();
  fill_idle_.disconnect();
  if (load_job_) {
    load_job_->alive = false;
    load_job_.reset();
  }
}

// Runs on a worker thread: no GTK here.
LanguagePage::LocaleData LanguagePage::read_locale_data() {
  LocaleData data;
  const auto generated = generated_locale_names(command_output("locale", "-a"));
  std::set<std::string> ready(generated.begin(), generated.end());
  const auto supported = parse_supported_locales(read_text("/usr/share/i18n/SUPPORTED"));
  std::set<std::string> seen;
  auto add_choice = [&](const std::string& name) {
    if (!seen.insert(name).second) {
      return;
    }
    LocaleChoice choice;
    choice.name = name;
    choice.generated = name == "C" || name == "C.UTF-8" || name == "POSIX" || ready.count(name) != 0;
    choice.pretty = locale_display_name(name);
    choice.label = choice.pretty == name ? name : choice.pretty + "  —  " + name;
    if (!choice.generated) {
      choice.label += " (not installed yet)";
    }
    data.locales.push_back(std::move(choice));
  };
  add_choice("C");
  add_choice("C.UTF-8");
  for (const auto& locale : supported) {
    add_choice(locale.name);
  }
  if (supported.empty()) {
    for (const auto& name : generated) {
      add_choice(name);
    }
  }
  std::sort(data.locales.begin(), data.locales.end(),
            [](const LocaleChoice& a, const LocaleChoice& b) { return a.name < b.name; });
  data.values = locale_file(read_text("/etc/default/locale"));
  return data;
}

void LanguagePage::set_loading(bool on) {
  loading_ = on;
  const bool usable = !on && !busy_;
  language_.set_sensitive(usable);
  dates_.set_sensitive(usable);
  numbers_.set_sensitive(usable);
  currency_.set_sensitive(usable);
  if (find_ != nullptr) {
    find_->set_sensitive(!on);
  }
  if (busy_ || spinner_ == nullptr) {
    return;
  }
  if (on) {
    spinner_->start();
    spinner_->get_parent()->set_no_show_all(false);
    spinner_->get_parent()->show_all();
    if (cancel_locale_ != nullptr) {
      cancel_locale_->hide();
    }
    if (status_ != nullptr) {
      status_->set_text("Loading languages…");
    }
  } else {
    spinner_->stop();
    spinner_->get_parent()->hide();
    if (status_ != nullptr) {
      status_->set_text("");
    }
  }
}

void LanguagePage::load() {
  if (loading_) {
    reload_again_ = true;
    return;
  }
  set_loading(true);
  if (load_job_) {
    load_job_->alive = false;
  }
  auto job = std::make_shared<LoadJob>();
  load_job_ = job;
  std::thread([job] {
    LocaleData data = read_locale_data();
    std::lock_guard<std::mutex> lock(job->mu);
    if (job->alive) {
      job->data = std::move(data);
      job->ready = true;
    }
  }).detach();
  load_poll_ = Glib::signal_timeout().connect(sigc::track_obj(
                                                  [this] {
                                                    poll_load();
                                                    return load_poll_.connected() && load_job_ != nullptr;
                                                  },
                                                  *this),
                                              30);
}

void LanguagePage::poll_load() {
  if (!load_job_) {
    return;
  }
  LocaleData data;
  {
    std::lock_guard<std::mutex> lock(load_job_->mu);
    if (!load_job_->ready) {
      return;
    }
    data = std::move(load_job_->data);
  }
  load_job_.reset();
  load_poll_.disconnect();
  values_ = std::move(data.values);
  std::string key;
  for (const auto& locale : data.locales) {
    key += locale.name;
    key += locale.generated ? "+" : "-";
  }
  if (key == listed_key_) {
    // Same list as on the last visit: keep the rows, only re-read the
    // choices from /etc/default/locale.
    finish_load();
    return;
  }
  listed_key_ = key;
  locales_ = std::move(data.locales);
  {
    Freeze freeze(freeze_);
    fill(language_, false);
    fill(dates_, true);
    fill(numbers_, true);
    fill(currency_, true);
  }
  fill_next_ = 0;
  // A slice per idle, after GTK has drawn: the spinner keeps turning and
  // the rest of the window keeps answering while about 500 rows go into
  // each of the four menus.
  fill_idle_ = Glib::signal_idle().connect(sigc::track_obj([this] { return fill_step(); }, *this),
                                           Glib::PRIORITY_DEFAULT_IDLE);
}

bool LanguagePage::fill_step() {
  Freeze freeze(freeze_);
  constexpr std::size_t kSlice = 40;
  const std::size_t end = std::min(locales_.size(), fill_next_ + kSlice);
  for (std::size_t i = fill_next_; i < end; ++i) {
    const auto& locale = locales_[i];
    language_.append(locale.name, locale.label);
    dates_.append(locale.name, locale.label);
    numbers_.append(locale.name, locale.label);
    currency_.append(locale.name, locale.label);
  }
  fill_next_ = end;
  if (fill_next_ < locales_.size()) {
    return true;
  }
  fill_idle_.disconnect();
  finish_load();
  return false;
}

void LanguagePage::finish_load() {
  {
    Freeze freeze(freeze_);
    const auto& values = values_;
    const auto pick = [](const std::map<std::string, std::string>& map, const char* key,
                         const std::string& fallback) {
      const auto found = map.find(key);
      return found == map.end() || found->second.empty() ? fallback : found->second;
    };
    const std::string lang = pick(values, "LANG", "C.UTF-8");
    language_.set_active_id(normalize_locale_name(lang));
    if (language_.get_active_row_number() < 0) {
      language_.set_active(0);
    }
    pinned_language_ = language_.get_active_id();
    auto regional = [&](Gtk::ComboBoxText& combo, const char* key) {
      const auto found = values.find(key);
      if (found == values.end() || found->second.empty() || found->second == lang) {
        combo.set_active_id("");
      } else {
        combo.set_active_id(normalize_locale_name(found->second));
        if (combo.get_active_row_number() < 0) {
          combo.set_active_id("");
        }
      }
    };
    regional(dates_, "LC_TIME");
    regional(numbers_, "LC_NUMERIC");
    regional(currency_, "LC_MONETARY");
  }
  set_loading(false);
  if (reload_again_) {
    reload_again_ = false;
    load();
  }
}

void LanguagePage::apply() {
  if (busy_ || loading_ || language_.get_active_id().empty()) {
    return;
  }
  const std::string lang = language_.get_active_id();
  auto regional = [&](Gtk::ComboBoxText& combo) {
    const std::string id = combo.get_active_id();
    return id.empty() ? lang : std::string(id);
  };
  const std::string dates = regional(dates_);
  const std::string numbers = regional(numbers_);
  const std::string currency = regional(currency_);
  std::string pending;
  for (const std::string& name : {lang, dates, numbers, currency}) {
    if (needs_generation(name) && pending.find(name) == std::string::npos) {
      if (!pending.empty()) {
        pending += ", ";
      }
      pending += name;
    }
  }
  const std::vector<std::string> args = {"set-locale", lang, dates, numbers, currency};
  if (!pending.empty()) {
    const auto alive = alive_;
    set_busy(true, "Generating " + pending + "… This can take a minute. Stop cancels it.");
    if (!alive || !alive->load()) {
      return;
    }
    session_.run_async(args, "", [this, alive](PrivResult result) {
      if (!alive || !alive->load()) {
        return;
      }
      set_busy(false, "");
      if (!result.ok) {
        if (result.error == "Cancelled." || result.error.find("cancelled") != std::string::npos) {
          Gtk::MessageDialog dialog(parent_, "Locale generation was cancelled.", false,
                                    Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK, true);
          dialog.set_secondary_text(_("The locale list was restored."));
          dialog.run();
        } else {
          tell(result.error);
        }
      }
      load();
    });
    return;
  }
  const PrivResult result = session_.run(args);
  if (!result.ok) {
    tell(result.error);
  }
  load();
}

void LanguagePage::tell(const std::string& message) {
  if (message.empty() || authentication_was_dismissed(message)) {
    return;
  }
  Gtk::MessageDialog dialog(parent_, message, false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true);
  dialog.run();
}

void LanguagePage::on_page_shown() {
  // The first visit is already reading the list (started when the page
  // was built); later visits read it again in the background.
  if (!loading_) {
    load();
  }
}

}  // namespace lcos
