// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_TERMINAL_SETTINGS_HPP
#define LCOS_LOGIC_TERMINAL_SETTINGS_HPP

#include <string>
#include <vector>

typedef struct _GKeyFile GKeyFile;

namespace lcos {

// One built-in Lunduke Terminal look (the terminal's --list-profiles), as
// the Terminal page shows it. Kept in step with Lunduke-Term src/profiles.cpp
// (1.1.0-4, d56badbd).
struct TerminalLook {
  const char* id;
  const char* name;     // short name on the page ("IBM 5151")
  const char* detail;   // second line ("Green MDA")
  const char* label;    // the terminal's own label ("IBM 5151 (green MDA)")
  int cols;
  int rows;
  const char* font;     // the look's own font family
  int font_px;          // the look's own text size
  bool monitor;         // one of the five monitor presets
  bool bezel_option;    // the monitor case can be turned on or off
};

constexpr const char* kTerminalDefaultLook = "amber";
constexpr const char* kTerminalCustomPrefix = "custom:";

// Built-in looks in the order the page lists them: the five monitors first.
const std::vector<TerminalLook>& terminal_looks();
const TerminalLook* find_terminal_look(const std::string& id);
// "custom:NAME" for a profile file, "NAME" back from an id (empty when the
// id is not a custom one).
std::string terminal_custom_id(const std::string& name);
std::string terminal_custom_name(const std::string& id);

// $XDG_CONFIG_HOME/lunduke-terminal and the files in it.
std::string terminal_config_dir();
std::string terminal_settings_path();
std::string terminal_profiles_dir();
// Names of profiles/*.ini (without .ini), sorted. A missing folder is empty.
std::vector<std::string> list_terminal_custom_profiles(const std::string& dir);

// The [terminal] group of settings.ini. Every other key, group and comment
// is kept as it was when the file is written back.
class TerminalSettings {
 public:
  TerminalSettings();
  ~TerminalSettings();
  TerminalSettings(const TerminalSettings&) = delete;
  TerminalSettings& operator=(const TerminalSettings&) = delete;

  // A missing file loads as empty and returns true. A file that is not a
  // key file returns false with a reason; the page then never writes over it.
  bool load_file(const std::string& path, std::string* error);
  bool load_data(const std::string& text, std::string* error);
  std::string to_data() const;
  // Creates the folder (0700) and replaces the file atomically (temporary
  // file in the same folder, then rename). A symlinked settings.ini is
  // written through to its target, which stays in place.
  bool save_file(const std::string& path, std::string* error) const;

  bool has(const char* key) const;
  std::string get_string(const char* key, const std::string& fallback) const;
  bool get_bool(const char* key, bool fallback) const;
  long long get_int(const char* key, long long fallback) const;
  double get_double(const char* key, double fallback) const;
  void set_string(const char* key, const std::string& value);
  void set_bool(const char* key, bool value);
  void set_int(const char* key, long long value);
  void remove(const char* key);

 private:
  GKeyFile* kf_ = nullptr;
};

// bell= is a comma list of visual, urgent and audible, or none. No key means
// urgent only, as in the terminal.
struct TerminalBell {
  bool visual = false;
  bool urgent = true;
  bool audible = false;
};
TerminalBell parse_terminal_bell(const std::string& text);
std::string terminal_bell_text(const TerminalBell& bell);

// scrollback-lines is 0 to 100000 (default 5000).
constexpr long long kTerminalDefaultHistory = 5000;
long long clamp_terminal_history(long long lines);
// "5,000 lines uses up to 13 MB of memory per window when full (80 columns)."
// Same estimate as the terminal's own Settings (32 bytes a cell, 64 a line).
std::string terminal_history_note(long long lines, int cols = 80);
// "5,000"
std::string terminal_group_digits(long long value);

}  // namespace lcos

#endif
