// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/software_page.hpp"
#include "i18n.hpp"

#include "ui_util.hpp"

#include <giomm/appinfo.h>
#include <giomm/contenttype.h>
#include <gdkmm/pixbuf.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <gtkmm/box.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/cellrendererpixbuf.h>
#include <gtkmm/button.h>
#include <gtkmm/dialog.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>

#include <algorithm>
#include <cstdio>
#include <set>

namespace lcos {
namespace {

constexpr const char* kWebWrapper = "xfce4-web-browser.desktop";
constexpr const char* kMailWrapper = "xfce4-mail-reader.desktop";
constexpr const char* kFileWrapper = "xfce4-file-manager.desktop";

std::string read_optional(const std::string& path, bool* existed) {
  if (!Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
    if (existed != nullptr) {
      *existed = false;
    }
    return {};
  }
  if (existed != nullptr) {
    *existed = true;
  }
  try {
    return Glib::file_get_contents(path);
  } catch (const Glib::Error&) {
    return {};
  }
}

bool write_text(const std::string& path, const std::string& text) {
  const auto slash = path.find_last_of('/');
  if (slash != std::string::npos) {
    g_mkdir_with_parents(path.substr(0, slash).c_str(), 0700);
  }
  try {
    Glib::file_set_contents(path, text);
    return true;
  } catch (const Glib::Error&) {
    return false;
  }
}

std::vector<std::string> data_dirs() {
  std::vector<std::string> dirs;
  dirs.push_back(Glib::get_user_data_dir());
  if (const char* env = g_getenv("XDG_DATA_DIRS")) {
    std::string current;
    for (const char character : std::string(env)) {
      if (character == ':') {
        if (!current.empty()) {
          dirs.push_back(current);
        }
        current.clear();
      } else {
        current.push_back(character);
      }
    }
    if (!current.empty()) {
      dirs.push_back(current);
    }
  }
  dirs.push_back("/usr/local/share");
  dirs.push_back("/usr/share");
  return dirs;
}

std::string helper_id(const std::string& filename) {
  if (filename.size() > 8 && filename.substr(filename.size() - 8) == ".desktop") {
    return filename.substr(0, filename.size() - 8);
  }
  return filename;
}

bool mime_matches(const std::vector<std::string>& types, const std::string& mime) {
  for (const auto& type : types) {
    if (type == mime) {
      return true;
    }
    const auto star = type.find("/*");
    if (star != std::string::npos && mime.size() >= star &&
        mime.compare(0, star, type, 0, star) == 0 &&
        (mime.size() == star || mime[star] == '/')) {
      return true;
    }
  }
  return false;
}

std::vector<std::string> colon_split(const char* text) {
  std::vector<std::string> dirs;
  if (text == nullptr) {
    return dirs;
  }
  std::string current;
  for (const char character : std::string(text)) {
    if (character == ':') {
      if (!current.empty()) {
        dirs.push_back(current);
      }
      current.clear();
    } else {
      current.push_back(character);
    }
  }
  if (!current.empty()) {
    dirs.push_back(current);
  }
  return dirs;
}

std::vector<std::string> config_dirs() {
  auto dirs = colon_split(g_getenv("XDG_CONFIG_DIRS"));
  if (dirs.empty()) {
    dirs.push_back("/etc/xdg");
  }
  return dirs;
}

bool ini_key(const std::string& text, const char* group, const std::string& key, std::string& value) {
  for (const auto& entry : ini_entries(text, group)) {
    if (entry.first == key) {
      value = entry.second;
      return true;
    }
  }
  return false;
}

std::string first_file_value(const std::vector<std::string>& paths, const char* group,
                             const std::string& key) {
  for (const auto& path : paths) {
    if (!Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
      continue;
    }
    try {
      std::string value;
      if (ini_key(Glib::file_get_contents(path), group, key, value) && !value.empty()) {
        return value;
      }
    } catch (const Glib::Error&) {
    }
  }
  return {};
}

std::string lower_copy(const std::string& text) {
  std::string out = text;
  for (char& character : out) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character - 'A' + 'a');
    }
  }
  return out;
}

}  // namespace

SoftwarePage::SoftwarePage() {
  begin_mnemonic_page();
  helpers_path_ = Glib::build_filename(Glib::get_user_config_dir(), "xfce4/helpers.rc");
  mime_path_ = Glib::build_filename(Glib::get_user_config_dir(), "mimeapps.list");
  helpers_text_ = read_optional(helpers_path_, &helpers_existed_);
  mime_text_ = read_optional(mime_path_, &mime_existed_);
  helpers_original_ = helpers_text_;
  mime_original_ = mime_text_;

  pack_start(notebook_, Gtk::PACK_EXPAND_WIDGET);

  auto* utilities = make_vbox(8);
  utilities->set_border_width(0);
  FormGrid form(180);
  form.add(_("Web browser"), browser_);
  form.add(_("Mail reader"), mail_);
  form.add(_("File manager"), files_);
  form.add(_("Terminal emulator"), terminal_);
  set_accessible_name(browser_, "Web browser");
  set_accessible_name(mail_, "Mail reader");
  set_accessible_name(files_, "File manager");
  set_accessible_name(terminal_, "Terminal emulator");
  // A note inside the card, styled like the notes on the other pages.
  form.add_full(*make_note(
      _("These programs open web links, email addresses, folders, and terminal windows for every application.")));
  utilities->pack_start(*make_frame(_("Utilities"), form.grid()), Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*utilities), "Utilities");

  auto* others = make_vbox(8);
  others->set_border_width(0);
  filter_.set_placeholder_text(_("Filter file types or applications"));
  set_accessible_name(filter_, "Search file types");
  others->pack_start(filter_, Gtk::PACK_SHRINK);
  notebook_.append_page(*make_page_scroll(*others), "Others");

  load_helpers();
  load_applications();
  rebuild_mime_rows();

  class Columns : public Gtk::TreeModel::ColumnRecord {
   public:
    Columns() {
      add(type);
      add(description);
      add(application);
      add(icon);
      add(tip);
    }
    Gtk::TreeModelColumn<Glib::ustring> type;
    Gtk::TreeModelColumn<Glib::ustring> description;
    Gtk::TreeModelColumn<Glib::ustring> application;
    Gtk::TreeModelColumn<Glib::RefPtr<Gdk::Pixbuf>> icon;
    Gtk::TreeModelColumn<Glib::ustring> tip;
  };
  // The column record must outlive the store. Keep it in a function-local
  // static so the model stays valid for the life of the process.
  static Columns columns;
  mime_store_ = Gtk::ListStore::create(columns);
  mime_view_.set_model(mime_store_);
  set_accessible_name(mime_view_, "File types");
  auto* icon_column = Gtk::manage(new Gtk::TreeViewColumn());
  auto* icon_cell = Gtk::manage(new Gtk::CellRendererPixbuf());
  icon_column->pack_start(*icon_cell, false);
  icon_column->add_attribute(icon_cell->property_pixbuf(), columns.icon);
  icon_column->set_sizing(Gtk::TREE_VIEW_COLUMN_FIXED);
  icon_column->set_fixed_width(28);
  mime_view_.append_column(*icon_column);
  mime_view_.append_column(_("File type"), columns.description);
  mime_view_.append_column(_("Default application"), columns.application);
  mime_view_.set_tooltip_column(4);
  fit_tree_view(mime_view_);
  mime_view_.set_headers_visible(true);
  // The text columns share the width; the icon column stays 28 px.
  mime_view_.get_column(1)->set_expand(true);
  mime_view_.get_column(2)->set_expand(true);
  auto* list_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*list_scroll);
  list_scroll->set_shadow_type(Gtk::SHADOW_IN);
  list_scroll->set_vexpand(true);
  list_scroll->add(mime_view_);
  others->pack_start(*list_scroll, Gtk::PACK_EXPAND_WIDGET);
  auto* choose = Gtk::manage(new Gtk::Button("Set default application…"));
  choose->set_halign(Gtk::ALIGN_START);
  others->pack_start(*choose, Gtk::PACK_SHRINK);
  filter_.signal_changed().connect(sigc::mem_fun(*this, &SoftwarePage::refill_mime_view));
  choose->signal_clicked().connect(sigc::mem_fun(*this, &SoftwarePage::choose_mime_default));
  refill_mime_view();

  auto wire = [this](Gtk::ComboBoxText& combo, const char* key, const char* wrapper,
                     const std::vector<std::string>* mimes) {
    combo.signal_changed().connect([this, &combo, key, wrapper, mimes] {
      if (freeze_ > 0) {
        return;
      }
      helpers_text_ = rc_assign(helpers_text_, key, combo.get_active_id());
      if (wrapper != nullptr && mimes != nullptr) {
        const std::string desktop = combo.get_active_id().empty()
                                        ? std::string()
                                        : std::string(wrapper);
        for (const auto& mime : *mimes) {
          mime_text_ = ini_assign(mime_text_, "Default Applications", mime, desktop);
          if (!desktop.empty()) {
            const std::string existing = ini_lookup(mime_text_, "Added Associations", mime);
            mime_text_ = ini_assign(mime_text_, "Added Associations", mime,
                                   prepend_desktop_id(existing, desktop));
          }
        }
      }
      if (!save_files()) {
        load_helpers();
        pending_changed.emit();
        return;
      }
      rebuild_mime_rows();
      refill_mime_view();
      pending_changed.emit();
    });
  };
  wire(browser_, "WebBrowser", kWebWrapper, &web_mimes_);
  wire(mail_, "MailReader", kMailWrapper, &mail_mimes_);
  wire(files_, "FileManager", kFileWrapper, &file_mimes_);
  wire(terminal_, "TerminalEmulator", nullptr, nullptr);
}

void SoftwarePage::load_helpers() {
  helpers_.clear();
  std::set<std::string> seen;
  auto consider = [&](const std::string& path) {
    const auto slash = path.find_last_of('/');
    const std::string filename = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::string id = helper_id(filename);
    if (!seen.insert(id).second) {
      return;
    }
    try {
      const DesktopFile file = parse_desktop_file(Glib::file_get_contents(path), id);
      if (file.hidden || file.category.empty()) {
        return;
      }
      helpers_.push_back(file);
    } catch (const Glib::Error&) {
    }
  };
  for (const auto& root : data_dirs()) {
    const std::string dir = Glib::build_filename(root, "xfce4/helpers");
    try {
      Glib::Dir listing(dir);
      for (const auto& name : listing) {
        if (name.size() > 8 && name.substr(name.size() - 8) == ".desktop") {
          consider(Glib::build_filename(dir, name));
        }
      }
    } catch (const Glib::Error&) {
    }
  }
  std::sort(helpers_.begin(), helpers_.end(), [](const DesktopFile& a, const DesktopFile& b) {
    return a.name < b.name;
  });

  auto fill = [this](Gtk::ComboBoxText& combo, const char* category, const char* key) {
    Freeze freeze(freeze_);
    combo.remove_all();
    combo.append("", _("Not set"));
    for (const auto& helper : helpers_) {
      if (helper.category == category) {
        combo.append(helper.id, helper.name);
      }
    }
    std::string current = rc_lookup(helpers_text_, key);
    if (current.empty()) {
      for (const auto& root : config_dirs()) {
        const std::string path = Glib::build_filename(root, "xfce4/helpers.rc");
        if (!Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
          continue;
        }
        try {
          current = rc_lookup(Glib::file_get_contents(path), key);
        } catch (const Glib::Error&) {
          current.clear();
        }
        if (!current.empty()) {
          break;
        }
      }
    }
    if (!current.empty()) {
      combo.set_active_id(current);
      if (combo.get_active_row_number() < 0) {
        combo.append(current, current);
        combo.set_active_id(current);
      }
    } else {
      combo.set_active_id("");
    }
  };
  fill(browser_, "WebBrowser", "WebBrowser");
  fill(mail_, "MailReader", "MailReader");
  fill(files_, "FileManager", "FileManager");
  fill(terminal_, "TerminalEmulator", "TerminalEmulator");

  auto wrapper_mimes = [](const std::string& filename, std::vector<std::string>& out) {
    for (const auto& root : data_dirs()) {
      const std::string path = Glib::build_filename(root, "applications", filename);
      if (!Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
        continue;
      }
      try {
        const DesktopFile file = parse_desktop_file(Glib::file_get_contents(path), filename);
        out = file.mime_types;
        return;
      } catch (const Glib::Error&) {
      }
    }
  };
  wrapper_mimes(kWebWrapper, web_mimes_);
  wrapper_mimes(kMailWrapper, mail_mimes_);
  wrapper_mimes(kFileWrapper, file_mimes_);
  if (web_mimes_.empty()) {
    web_mimes_ = {"x-scheme-handler/http", "x-scheme-handler/https", "text/html"};
  }
  if (mail_mimes_.empty()) {
    mail_mimes_ = {"x-scheme-handler/mailto"};
  }
  if (file_mimes_.empty()) {
    file_mimes_ = {"inode/directory"};
  }
}

void SoftwarePage::load_applications() {
  std::set<std::string> seen;
  for (const auto& root : data_dirs()) {
    const std::string dir = Glib::build_filename(root, "applications");
    std::vector<std::string> names;
    try {
      Glib::Dir listing(dir);
      for (const auto& name : listing) {
        names.push_back(name);
      }
    } catch (const Glib::Error&) {
      continue;
    }
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
      if (name.size() <= 8 || name.substr(name.size() - 8) != ".desktop") {
        continue;
      }
      if (!seen.insert(name).second) {
        continue;
      }
      try {
        DesktopFile file =
            parse_desktop_file(Glib::file_get_contents(Glib::build_filename(dir, name)), name);
        if (file.hidden || !file.application) {
          continue;
        }
        applications_.push_back(std::move(file));
      } catch (const Glib::Error&) {
      }
    }
  }
  std::sort(applications_.begin(), applications_.end(),
            [](const DesktopFile& a, const DesktopFile& b) { return a.name < b.name; });
}

std::string SoftwarePage::app_name(const std::string& desktop_id) const {
  if (desktop_id.empty()) {
    return {};
  }
  for (const auto& app : applications_) {
    if (app.id == desktop_id) {
      return app.name;
    }
  }
  return desktop_id;
}

void SoftwarePage::rebuild_mime_rows() {
  mime_rows_.clear();
  std::set<std::string> types;
  std::set<std::string> handled;
  for (const char* group : {"Default Applications", "Added Associations"}) {
    for (const auto& entry : ini_entries(mime_text_, group)) {
      types.insert(entry.first);
    }
  }
  for (const auto& app : applications_) {
    for (const auto& type : app.mime_types) {
      types.insert(type);
      handled.insert(type);
    }
  }
  mime_rows_.reserve(types.size());
  for (const auto& type : types) {
    MimeRow row;
    row.type = type;
    try {
      row.description = Gio::content_type_get_description(type);
    } catch (const Glib::Error&) {
      row.description.clear();
    }
    if (row.description.empty() || row.description == type) {
      row.description = type;
    }
    bool explicit_default = false;
    std::string from_user;
    if (ini_key(mime_text_, "Default Applications", type, from_user)) {
      row.desktop_id = from_user;
      explicit_default = true;
    } else {
      std::vector<std::string> paths;
      for (const auto& root : config_dirs()) {
        paths.push_back(Glib::build_filename(root, "mimeapps.list"));
      }
      for (const auto& root : data_dirs()) {
        paths.push_back(Glib::build_filename(root, "applications/mimeapps.list"));
        paths.push_back(Glib::build_filename(root, "applications/xfce-mimeapps.list"));
        paths.push_back(Glib::build_filename(root, "applications/defaults.list"));
      }
      row.desktop_id = first_file_value(paths, "Default Applications", type);
      explicit_default = !row.desktop_id.empty();
    }
    const auto semi = row.desktop_id.find(';');
    if (semi != std::string::npos) {
      row.desktop_id.resize(semi);
    }
    if (row.desktop_id.empty()) {
      try {
        if (auto info = Gio::AppInfo::get_default_for_type(type, false)) {
          const std::string id = info->get_id();
          if (!id.empty()) {
            row.desktop_id = id;
            row.system_default = true;
            row.app_name = info->get_display_name() + " (system)";
          }
        }
      } catch (const Glib::Error&) {
      }
    }
    if (row.app_name.empty()) {
      row.app_name = app_name(row.desktop_id);
    }
    const bool known = handled.count(type) != 0 || explicit_default || row.system_default;
    if (!known) {
      continue;
    }
    mime_rows_.push_back(std::move(row));
  }
}

void SoftwarePage::refill_mime_view() {
  if (!mime_store_) {
    return;
  }
  mime_store_->clear();
  const std::string needle = lower_copy(filter_.get_text());
  auto theme = Gtk::IconTheme::get_default();
  for (const auto& row : mime_rows_) {
    if (!needle.empty() && lower_copy(row.type).find(needle) == std::string::npos &&
        lower_copy(row.description).find(needle) == std::string::npos &&
        lower_copy(row.app_name).find(needle) == std::string::npos) {
      continue;
    }
    Glib::RefPtr<Gdk::Pixbuf> icon;
    try {
      if (auto gicon = Gio::content_type_get_icon(row.type)) {
        auto info = theme->lookup_icon(gicon, 16, Gtk::ICON_LOOKUP_FORCE_SIZE);
        if (info) {
          icon = info.load_icon();
        }
      }
    } catch (const Glib::Error&) {
    }
    auto iter = mime_store_->append();
    iter->set_value(0, Glib::ustring(row.type));
    iter->set_value(1, Glib::ustring(row.description.empty() ? row.type : row.description));
    iter->set_value(2, Glib::ustring(row.app_name.empty() ? "—" : row.app_name));
    iter->set_value(3, icon);
    iter->set_value(4, Glib::ustring(row.type));
  }
}

bool SoftwarePage::save_files() {
  bool ok = true;
  if (helpers_text_ != helpers_original_ || helpers_existed_) {
    if (helpers_text_ != read_optional(helpers_path_, nullptr) || !helpers_existed_) {
      ok = write_text(helpers_path_, helpers_text_) && ok;
    }
  } else if (!helpers_text_.empty()) {
    ok = write_text(helpers_path_, helpers_text_) && ok;
  }
  if (!mime_text_.empty() || mime_existed_) {
    ok = write_text(mime_path_, mime_text_) && ok;
  }
  if (!ok) {
    report_error(*this, _("Default Software"),
                 _("The default applications could not be saved."));
    helpers_text_ = read_optional(helpers_path_, &helpers_existed_);
    mime_text_ = read_optional(mime_path_, &mime_existed_);
    helpers_original_ = helpers_text_;
    mime_original_ = mime_text_;
  }
  return ok;
}

void SoftwarePage::choose_mime_default() {
  auto iter = mime_view_.get_selection()->get_selected();
  if (!iter) {
    return;
  }
  Glib::ustring type;
  Glib::ustring description;
  iter->get_value(0, type);
  iter->get_value(1, description);
  std::string current;
  for (const auto& row : mime_rows_) {
    if (row.type == std::string(type)) {
      current = row.desktop_id;
      break;
    }
  }
  Gtk::Dialog dialog(_("Default application"), true);
  if (auto* top = dynamic_cast<Gtk::Window*>(get_toplevel())) {
    dialog.set_transient_for(*top);
  }
  dialog.set_default_size(420, 140);
  auto* combo = Gtk::manage(new Gtk::ComboBoxText());
  combo->append("", _("None"));
  for (const auto& app : applications_) {
    if (app.no_display && app.id != current) {
      continue;
    }
    if (mime_matches(app.mime_types, type) || app.id == current) {
      combo->append(app.id, app.name);
    }
  }
  if (!current.empty() && combo->get_model()) {
    combo->set_active_id(current);
  }
  if (combo->get_active_row_number() < 0) {
    if (!current.empty()) {
      combo->append(current, current);
      combo->set_active_id(current);
    } else {
      combo->set_active(0);
    }
  }
  auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
  row->set_border_width(12);
  auto* label = make_label(description.empty() ? std::string(type)
                                              : std::string(description) + "\n" + std::string(type));
  label->set_line_wrap(true);
  row->pack_start(*label, Gtk::PACK_SHRINK);
  row->pack_start(*combo, Gtk::PACK_SHRINK);
  dialog.get_content_area()->pack_start(*row, Gtk::PACK_EXPAND_WIDGET);
  dialog.add_button(_("Cancel"), Gtk::RESPONSE_CANCEL);
  dialog.add_button(_("Set"), Gtk::RESPONSE_OK);
  dialog.show_all();
  if (dialog.run() != Gtk::RESPONSE_OK) {
    return;
  }
  const std::string chosen = combo->get_active_id();
  mime_text_ = ini_assign(mime_text_, "Default Applications", type, chosen);
  if (!chosen.empty()) {
    const std::string existing = ini_lookup(mime_text_, "Added Associations", type);
    mime_text_ = ini_assign(mime_text_, "Added Associations", type, prepend_desktop_id(existing, chosen));
  }
  if (!save_files()) {
    mime_text_ = read_optional(mime_path_, &mime_existed_);
    rebuild_mime_rows();
    refill_mime_view();
    pending_changed.emit();
    return;
  }
  rebuild_mime_rows();
  refill_mime_view();
  pending_changed.emit();
}

bool SoftwarePage::has_pending() const {
  return helpers_text_ != helpers_original_ || mime_text_ != mime_original_;
}

bool SoftwarePage::commit_pending() {
  if (!has_pending()) {
    return true;
  }
  if (!save_files()) {
    return false;
  }
  helpers_original_ = helpers_text_;
  mime_original_ = mime_text_;
  helpers_existed_ = Glib::file_test(helpers_path_, Glib::FILE_TEST_EXISTS);
  mime_existed_ = Glib::file_test(mime_path_, Glib::FILE_TEST_EXISTS);
  pending_changed.emit();
  return true;
}

void SoftwarePage::revert_page() {
  if (helpers_text_ == helpers_original_ && mime_text_ == mime_original_) {
    return;
  }
  helpers_text_ = helpers_original_;
  mime_text_ = mime_original_;
  if (helpers_existed_) {
    write_text(helpers_path_, helpers_original_);
  } else if (Glib::file_test(helpers_path_, Glib::FILE_TEST_EXISTS)) {
    std::remove(helpers_path_.c_str());
  }
  if (mime_existed_) {
    write_text(mime_path_, mime_original_);
  } else if (Glib::file_test(mime_path_, Glib::FILE_TEST_EXISTS)) {
    std::remove(mime_path_.c_str());
  }
  load_helpers();
  rebuild_mime_rows();
  refill_mime_view();
  pending_changed.emit();
}

bool SoftwarePage::discard_pending() {
  if (!has_pending()) {
    return false;
  }
  revert_page();
  return true;
}

std::string SoftwarePage::pending_detail() const {
  if (!has_pending()) {
    return {};
  }
  return "Default applications have been changed.";
}

void SoftwarePage::reload_from_store() {
  helpers_text_ = read_optional(helpers_path_, &helpers_existed_);
  mime_text_ = read_optional(mime_path_, &mime_existed_);
  if (!has_pending()) {
    helpers_original_ = helpers_text_;
    mime_original_ = mime_text_;
  }
  load_helpers();
  rebuild_mime_rows();
  refill_mime_view();
}

void SoftwarePage::prepare_screenshot(int index) {
  if (index >= 0 && index < notebook_.get_n_pages()) {
    notebook_.set_current_page(index);
  }
}

std::string SoftwarePage::screenshot_suffix(int index) const {
  return index == 1 ? "others" : "utilities";
}

}  // namespace lcos
