// SPDX-License-Identifier: GPL-3.0-or-later

#include "host_info.hpp"

#include "text.hpp"

#include <glib.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <sstream>

namespace lcos {
namespace fs = std::filesystem;

namespace {

std::string unquote(std::string value) {
  value = trim_copy(value);
  if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                            (value.front() == '\'' && value.back() == '\''))) {
    value = value.substr(1, value.size() - 2);
  }
  return value;
}

std::string read_file(const fs::path& path) {
  std::ifstream in(path);
  if (!in) {
    return {};
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

bool hex_byte(const std::string& text, unsigned& value) {
  if (text.empty()) {
    return false;
  }
  try {
    std::size_t used = 0;
    value = static_cast<unsigned>(std::stoul(text, &used, 16));
    return used == text.size();
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace

namespace {

std::string lower_copy(std::string text) {
  for (char& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

}  // namespace

// Removes the codename from a display line: a parenthesized group that is
// the codename or a single trailing word (a release name in parentheses), and the
// codename standing alone as a word. "Beta 1" and "(Beta 1)" stay.
std::string strip_codename(const std::string& line, const std::string& codename) {
  std::string text = line;
  const std::string needle = lower_copy(codename);
  // Trailing "(word)" group.
  for (;;) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
      text.pop_back();
    }
    if (text.empty() || text.back() != ')') {
      break;
    }
    const auto open = text.rfind('(');
    if (open == std::string::npos) {
      break;
    }
    const std::string inner = text.substr(open + 1, text.size() - open - 2);
    const bool single_word = !inner.empty() && inner.find(' ') == std::string::npos;
    if (single_word || (!needle.empty() && lower_copy(inner) == needle)) {
      text.erase(open);
      continue;
    }
    break;
  }
  // The codename as a bare word anywhere in the line.
  if (!needle.empty()) {
    std::string out;
    std::istringstream words(text);
    std::string word;
    while (words >> word) {
      if (lower_copy(word) == needle) {
        continue;
      }
      if (!out.empty()) {
        out += ' ';
      }
      out += word;
    }
    text = out;
  }
  while (!text.empty() && text.back() == ' ') {
    text.pop_back();
  }
  return text;
}

OsIdentity parse_os_release(const std::string& text) {
  OsIdentity id;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    line = trim_copy(line);
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const auto eq = line.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    const std::string key = trim_copy(line.substr(0, eq));
    const std::string value = unquote(line.substr(eq + 1));
    if (key == "NAME") {
      id.name = value;
    } else if (key == "ID") {
      id.id = value;
    } else if (key == "VERSION") {
      id.version = value;
    } else if (key == "VERSION_ID" && id.version.empty()) {
      id.version = value;
    } else if (key == "PRETTY_NAME") {
      id.pretty_name = value;
    } else if (key == "VERSION_CODENAME" || (key == "UBUNTU_CODENAME" && id.codename.empty())) {
      id.codename = value;
    }
  }
  if (!id.pretty_name.empty()) {
    id.version_line = id.pretty_name;
  } else if (!id.name.empty() && !id.version.empty()) {
    id.version_line = id.name + " " + id.version;
  } else if (!id.name.empty()) {
    id.version_line = id.name;
  }
  id.kicker = id.name;
  // The codename is an internal release name; it is never shown (TEST-PASS L3).
  id.version_line = strip_codename(id.version_line, id.codename);
  id.version_detail = id.version_line;
  return id;
}

bool os_identity_is_lcos(const OsIdentity& identity) {
  auto has = [](std::string text) {
    for (char& c : text) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text.find("lcos") != std::string::npos;
  };
  return has(identity.name) || has(identity.id) || has(identity.pretty_name);
}

ProcessorInfo parse_cpuinfo(const std::string& text) {
  ProcessorInfo info;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const std::string key = trim_copy(line.substr(0, colon));
    const std::string value = trim_copy(line.substr(colon + 1));
    if (key == "processor") {
      ++info.threads;
    } else if (info.model.empty() && (key == "model name" || key == "Hardware" || key == "Model")) {
      info.model = value;
    }
  }
  // TEST-PASS L2: "(R)" and "(TM)" marks add width without telling anyone
  // anything, so the name fits on one line.
  for (const char* mark : {"(R)", "(r)", "(TM)", "(tm)"}) {
    for (auto at = info.model.find(mark); at != std::string::npos; at = info.model.find(mark)) {
      info.model.erase(at, std::char_traits<char>::length(mark));
    }
  }
  for (auto at = info.model.find("  "); at != std::string::npos; at = info.model.find("  ")) {
    info.model.erase(at, 1);
  }
  info.model = trim_copy(info.model);
  if (info.model.empty()) {
    info.label = info.threads > 0 ? "Unknown processor" : "";
  } else if (info.threads > 1) {
    info.label = info.model + " × " + std::to_string(info.threads);
  } else {
    info.label = info.model;
  }
  return info;
}

long long meminfo_total_kib(const std::string& text) {
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (line.compare(0, 9, "MemTotal:") != 0) {
      continue;
    }
    std::istringstream row(line.substr(9));
    long long kib = 0;
    row >> kib;
    return kib > 0 ? kib : 0;
  }
  return 0;
}

std::string format_gigabytes(long long bytes) {
  if (bytes < 0) {
    bytes = 0;
  }
  const double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
  if (gb >= 10.0 || std::abs(gb - std::round(gb)) < 0.08) {
    return std::to_string(static_cast<long long>(std::llround(gb))) + " GB";
  }
  std::ostringstream out;
  out.setf(std::ios::fixed);
  out.precision(1);
  out << gb << " GB";
  return out.str();
}

std::string pci_device_name(const std::string& pci_ids_text, unsigned vendor, unsigned device) {
  char vendor_key[8];
  char device_key[8];
  std::snprintf(vendor_key, sizeof vendor_key, "%04x", vendor & 0xffff);
  std::snprintf(device_key, sizeof device_key, "%04x", device & 0xffff);
  std::istringstream in(pci_ids_text);
  std::string line;
  bool in_vendor = false;
  std::string vendor_name;
  while (std::getline(in, line)) {
    if (line.empty() || line.front() == '#') {
      continue;
    }
    if (line.front() != '\t') {
      in_vendor = line.size() > 5 && line.compare(0, 4, vendor_key) == 0 && line[4] == ' ';
      if (in_vendor) {
        vendor_name = trim_copy(line.substr(5));
      }
      continue;
    }
    if (!in_vendor || (line.size() > 1 && line[1] == '\t')) {
      continue;
    }
    if (line.size() > 6 && line.compare(1, 4, device_key) == 0) {
      const std::string name = trim_copy(line.substr(6));
      if (!name.empty()) {
        return name;
      }
    }
  }
  return vendor_name;
}

std::string xlibre_version_label(const std::string& version_text) {
  std::istringstream in(version_text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string trimmed = trim_copy(line);
    const std::string markers[] = {"XLibre X Server ", "X.Org X Server ", "X.Org X server ",
                                   "XLibre version: ", "X.Org version: "};
    for (const std::string& marker : markers) {
      const auto pos = trimmed.find(marker);
      if (pos == std::string::npos) {
        continue;
      }
      std::string version = trim_copy(trimmed.substr(pos + marker.size()));
      const auto stop = version.find_first_of(" \t(");
      if (stop != std::string::npos) {
        version = version.substr(0, stop);
      }
      if (!version.empty()) {
        return "XLibre " + version;
      }
    }
  }
  return {};
}

std::string format_uptime_seconds(long long seconds) {
  if (seconds < 0) {
    return {};
  }
  const long long days = seconds / 86400;
  seconds %= 86400;
  const long long hours = seconds / 3600;
  seconds %= 3600;
  const long long minutes = seconds / 60;
  auto piece = [](long long count, const char* one, const char* many) {
    return std::to_string(count) + " " + (count == 1 ? one : many);
  };
  if (days > 0 && hours > 0) {
    return piece(days, "day", "days") + " " + piece(hours, "hour", "hours");
  }
  if (days > 0) {
    return piece(days, "day", "days");
  }
  if (hours > 0 && minutes > 0) {
    return piece(hours, "hour", "hours") + " " + piece(minutes, "minute", "minutes");
  }
  if (hours > 0) {
    return piece(hours, "hour", "hours");
  }
  if (minutes > 0) {
    return piece(minutes, "minute", "minutes");
  }
  return "Less than a minute";
}

std::string format_pixels(int width, int height) {
  if (width <= 0 || height <= 0) {
    return {};
  }
  return std::to_string(width) + "×" + std::to_string(height);
}

namespace {

std::string report_value(const std::string& value) {
  return value.empty() ? "Unavailable" : value;
}

std::string command_output(const char* program, const char* argument) {
  gchar* stdout_text = nullptr;
  gchar* stderr_text = nullptr;
  gint status = 0;
  gchar* argv_with_arg[] = {const_cast<gchar*>(program), const_cast<gchar*>(argument), nullptr};
  gchar* argv_plain[] = {const_cast<gchar*>(program), nullptr};
  gchar** argv = argument != nullptr ? argv_with_arg : argv_plain;
  GError* error = nullptr;
  if (!g_spawn_sync(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, &stdout_text,
                    &stderr_text, &status, &error)) {
    if (error != nullptr) {
      g_error_free(error);
    }
    g_free(stdout_text);
    g_free(stderr_text);
    return {};
  }
  std::string out;
  if (stdout_text != nullptr) {
    out.append(stdout_text);
  }
  if (stderr_text != nullptr) {
    out.append(stderr_text);
  }
  if (out.size() > 8192) {
    out.resize(8192);
  }
  g_free(stdout_text);
  g_free(stderr_text);
  return out;
}

std::string read_uptime_label() {
  const std::string text = read_file("/proc/uptime");
  if (text.empty()) {
    return {};
  }
  try {
    const double seconds = std::stod(text);
    if (seconds < 0) {
      return {};
    }
    return format_uptime_seconds(static_cast<long long>(seconds));
  } catch (const std::exception&) {
    return {};
  }
}

}  // namespace

std::string system_info_report(const HostFacts& facts) {
  std::ostringstream out;
  out << "Version: " << report_value(facts.version_detail.empty() ? facts.version_line : facts.version_detail)
      << "\n";
  out << "Hostname: " << report_value(facts.hostname) << "\n";
  out << "Kernel: " << report_value(facts.kernel) << "\n";
  out << "XLibre: " << report_value(facts.xserver) << "\n";
  out << "Uptime: " << report_value(facts.uptime) << "\n";
  out << "Resolution: " << report_value(facts.resolution) << "\n";
  out << "Processor: " << report_value(facts.processor) << "\n";
  out << "Memory: " << report_value(facts.memory) << "\n";
  out << "Graphics: " << report_value(facts.graphics) << "\n";
  out << "Storage: " << report_value(facts.storage) << "\n";
  return out.str();
}

namespace {

struct SlowFacts {
  std::string xserver;
  std::string graphics;
};

SlowFacts compute_slow_facts() {
  SlowFacts slow;
  const char* version_programs[] = {"Xorg", "/usr/lib/xorg/Xorg", "/usr/bin/Xorg", "xdpyinfo"};
  const char* version_arguments[] = {"-version", "-version", "-version", nullptr};
  for (int i = 0; i < 4; ++i) {
    slow.xserver = xlibre_version_label(command_output(version_programs[i], version_arguments[i]));
    if (!slow.xserver.empty()) {
      break;
    }
  }
  std::string pci_ids = read_file("/usr/share/misc/pci.ids");
  if (pci_ids.empty()) {
    pci_ids = read_file("/usr/share/hwdata/pci.ids");
  }
  std::string graphics;
  std::error_code error;
  const fs::path drm("/sys/class/drm");
  if (fs::is_directory(drm, error)) {
    for (const auto& item : fs::directory_iterator(drm, error)) {
      error.clear();
      const std::string name = item.path().filename().string();
      if (name.compare(0, 4, "card") != 0 || name.find('-') != std::string::npos) {
        continue;
      }
      const fs::path device = item.path() / "device";
      std::string driver;
      std::error_code link_error;
      const fs::path driver_link = fs::read_symlink(device / "driver", link_error);
      if (!link_error) {
        driver = driver_link.filename().string();
      }
      if (driver == "efi-framebuffer" || driver == "simple-framebuffer" || driver == "vesa") {
        continue;
      }
      unsigned vendor = 0;
      unsigned device_id = 0;
      const std::string vendor_text = trim_copy(read_file(device / "vendor"));
      const std::string device_text = trim_copy(read_file(device / "device"));
      std::string label;
      if (!vendor_text.empty() && vendor_text[0] == '0' &&
          hex_byte(vendor_text.substr(vendor_text[1] == 'x' ? 2 : 0), vendor) &&
          !device_text.empty() && device_text[0] == '0' &&
          hex_byte(device_text.substr(device_text[1] == 'x' ? 2 : 0), device_id)) {
        label = pci_device_name(pci_ids, vendor, device_id);
      }
      if (label.empty() && !driver.empty()) {
        label = driver;
      }
      if (label.empty()) {
        continue;
      }
      if (!graphics.empty()) {
        graphics += ", ";
      }
      graphics += label;
    }
  }
  slow.graphics = graphics.empty() ? "Unavailable" : graphics;
  return slow;
}

std::mutex& slow_mutex() {
  static std::mutex mutex;
  return mutex;
}

struct SlowState {
  std::shared_future<SlowFacts> facts;
  std::chrono::steady_clock::time_point started;
  // The newest finished lookup, kept while a refresh runs.
  SlowFacts last;
  bool have_last = false;
};

// Guarded by slow_mutex(). A lookup still running at exit is waited for
// here rather than left running while the process tears down.
SlowState& slow_state() {
  static SlowState state;
  return state;
}

bool slow_failed(const SlowFacts& facts) {
  return facts.xserver.empty() || facts.graphics.empty() || facts.graphics == "Unavailable";
}

// Caller holds slow_mutex().
void start_slow_locked() {
  SlowState& state = slow_state();
  state.facts = std::async(std::launch::async, compute_slow_facts).share();
  state.started = std::chrono::steady_clock::now();
}

}  // namespace

void prefetch_host_facts() {
  std::lock_guard<std::mutex> lock(slow_mutex());
  if (!slow_state().facts.valid()) {
    start_slow_locked();
  }
}

bool host_facts_ready() {
  std::shared_future<SlowFacts> facts;
  {
    std::lock_guard<std::mutex> lock(slow_mutex());
    facts = slow_state().facts;
  }
  return facts.valid() && facts.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void refresh_host_facts_if_stale(std::chrono::seconds max_age) {
  std::lock_guard<std::mutex> lock(slow_mutex());
  SlowState& state = slow_state();
  if (!state.facts.valid()) {
    start_slow_locked();
    return;
  }
  if (state.facts.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
    return;  // still running
  }
  const bool old = std::chrono::steady_clock::now() - state.started > max_age;
  if (old || slow_failed(state.facts.get())) {
    state.last = state.facts.get();
    state.have_last = true;
    start_slow_locked();
  }
}

namespace {

// The X server and graphics lines: waits for the newest lookup when asked
// to, otherwise the newest finished one.
SlowFacts current_slow_facts(bool wait, bool* ready) {
  prefetch_host_facts();
  std::shared_future<SlowFacts> facts;
  {
    std::lock_guard<std::mutex> lock(slow_mutex());
    facts = slow_state().facts;
  }
  const bool done = wait || facts.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
  if (ready != nullptr) {
    *ready = done;
  }
  if (done) {
    SlowFacts result = facts.get();
    std::lock_guard<std::mutex> lock(slow_mutex());
    SlowState& state = slow_state();
    // Only the newest lookup replaces what was last shown.
    if (state.facts.valid() && state.facts.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      state.last = state.facts.get();
      state.have_last = true;
    }
    return result;
  }
  std::lock_guard<std::mutex> lock(slow_mutex());
  return slow_state().have_last ? slow_state().last : SlowFacts{};
}

}  // namespace

HostFacts read_host_facts(bool wait, bool* slow_ready) {
  HostFacts facts;
  const OsIdentity os = parse_os_release(read_file("/etc/os-release"));
  facts.lcos = os_identity_is_lcos(os);
  facts.kicker = os.kicker;
  facts.version_line = os.version_line.empty() ? "Unknown system" : os.version_line;
  facts.version_detail = os.version_detail.empty() ? facts.version_line : os.version_detail;
  facts.kernel = trim_copy(read_file("/proc/sys/kernel/osrelease"));
  facts.uptime = read_uptime_label();

  char host[256] = {};
  if (gethostname(host, sizeof(host) - 1) == 0 && host[0] != '\0') {
    facts.hostname = host;
  }

  const ProcessorInfo cpu = parse_cpuinfo(read_file("/proc/cpuinfo"));
  facts.processor = cpu.label.empty() ? "Unavailable" : cpu.label;

  const long long kib = meminfo_total_kib(read_file("/proc/meminfo"));
  facts.memory = kib > 0 ? format_gigabytes(kib * 1024) : "Unavailable";

  // The X server and graphics lines rarely change. They cost an Xorg
  // -version run (up to four commands when it is not on the PATH) and a read
  // of the whole pci.ids file, so they are worked out on a worker thread
  // that starts with the window (prefetch_host_facts) and again when
  // Overview finds them old (refresh_host_facts_if_stale).
  const SlowFacts slow = current_slow_facts(wait, slow_ready);
  facts.xserver = slow.xserver;
  facts.graphics = slow.graphics;

  std::error_code error;
  unsigned long long disk_bytes = 0;
  const fs::path block("/sys/block");
  if (fs::is_directory(block, error)) {
    for (const auto& item : fs::directory_iterator(block, error)) {
      error.clear();
      const std::string name = item.path().filename().string();
      if (name.compare(0, 4, "loop") == 0 || name.compare(0, 3, "ram") == 0 ||
          name.compare(0, 2, "fd") == 0 || name.compare(0, 2, "sr") == 0 ||
          name.compare(0, 4, "zram") == 0) {
        continue;
      }
      const std::string size_text = trim_copy(read_file(item.path() / "size"));
      if (size_text.empty()) {
        continue;
      }
      try {
        const unsigned long long sectors = std::stoull(size_text);
        disk_bytes = std::max(disk_bytes, sectors * 512ULL);
      } catch (const std::exception&) {
      }
    }
  }
  struct statvfs fsinfo {};
  long long free_bytes = 0;
  long long fs_bytes = 0;
  if (statvfs("/", &fsinfo) == 0) {
    fs_bytes = static_cast<long long>(fsinfo.f_blocks) * static_cast<long long>(fsinfo.f_frsize);
    free_bytes = static_cast<long long>(fsinfo.f_bavail) * static_cast<long long>(fsinfo.f_frsize);
  }
  const long long total = disk_bytes > 0 ? static_cast<long long>(disk_bytes) : fs_bytes;
  if (total > 0) {
    facts.storage = format_gigabytes(total) + " · " + format_gigabytes(free_bytes) + " free";
  } else {
    facts.storage = "Unavailable";
  }
  return facts;
}

}  // namespace lcos
