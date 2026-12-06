// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/bluetooth_model.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstdlib>

#include <algorithm>
#include <cctype>

namespace lcos {

std::string bluetooth_device_icon(const std::string& icon) {
  static const char* known[] = {
      "phone",           "smartphone",      "computer",         "audio-card",
      "audio-headphones","audio-headset",   "audio-speakers",   "input-keyboard",
      "input-mouse",     "input-gaming",    "input-tablet",     "camera-photo",
      "camera-video",    "printer",         "modem",            "network-wireless",
      "multimedia-player","scanner",        "video-display"};
  for (const char* name : known) {
    if (icon == name) {
      return icon == std::string("audio-headset") ? "audio-headphones" : icon;
    }
  }
  return "bluetooth";
}

std::string bluetooth_device_status(const BtDevice& device) {
  std::string text;
  if (device.connected) {
    text = "Connected";
  } else if (device.paired) {
    text = "Paired";
  } else {
    text = "Not paired";
  }
  if (device.trusted) {
    text += " · Trusted";
  }
  if (!device.address.empty()) {
    text += " · " + device.address;
  }
  return text;
}


std::vector<std::pair<unsigned, std::string>> discoverable_timeout_choices() {
  return {{60, "1 minute"}, {180, "3 minutes"}, {300, "5 minutes"}, {600, "10 minutes"},
          {1800, "30 minutes"}, {0, "Until turned off"}};
}

std::string discoverable_timeout_label(unsigned seconds) {
  for (const auto& choice : discoverable_timeout_choices()) {
    if (choice.first == seconds) {
      return choice.second;
    }
  }
  if (seconds % 60 == 0) {
    return std::to_string(seconds / 60) + " minutes";
  }
  return std::to_string(seconds) + " seconds";
}

std::string bluetooth_alias_error(const std::string& alias) {
  if (alias.find_first_not_of(" \t") == std::string::npos) {
    return "Enter a name.";
  }
  if (alias.size() > 248) {
    return "That name is too long. Use a shorter name (up to about 240 letters; fewer for accented or "
           "non-Latin letters).";
  }
  for (char character : alias) {
    if (static_cast<unsigned char>(character) < 0x20 || character == 0x7f) {
      return "A Bluetooth name cannot contain control characters.";
    }
  }
  return {};
}

bool bluetooth_can_receive_files(const BtDevice& device) {
  for (const auto& uuid : device.uuids) {
    std::string lower = uuid;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.rfind("00001105-", 0) == 0) {
      return true;
    }
  }
  return false;
}

std::string bluetooth_passkey_text(unsigned passkey) {
  std::string text = std::to_string(passkey % 1000000);
  while (text.size() < 6) {
    text.insert(text.begin(), '0');
  }
  return text;
}

bool bluetooth_pin_ok(const std::string& pin) { return !pin.empty() && pin.size() <= 16; }

bool bluetooth_passkey_parse(const std::string& text, unsigned& passkey) {
  if (text.empty() || text.size() > 6 ||
      !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) {
    return false;
  }
  passkey = static_cast<unsigned>(std::stoul(text));
  return passkey <= 999999;
}

namespace {

// Decodes one UTF-8 sequence at text[i]; returns its length (1 for a stray
// byte) and the code point in *code (0xFFFD for a stray byte).
std::size_t utf8_step(const std::string& text, std::size_t i, unsigned* code) {
  const unsigned char lead = static_cast<unsigned char>(text[i]);
  std::size_t length = 1;
  unsigned value = lead;
  if (lead >= 0xF0 && lead <= 0xF4) {
    length = 4;
    value = lead & 0x07;
  } else if (lead >= 0xE0) {
    length = 3;
    value = lead & 0x0F;
  } else if (lead >= 0xC2 && lead < 0xE0) {
    length = 2;
    value = lead & 0x1F;
  } else if (lead >= 0x80) {
    *code = 0xFFFD;
    return 1;
  }
  if (i + length > text.size()) {
    *code = 0xFFFD;
    return 1;
  }
  for (std::size_t k = 1; k < length; ++k) {
    const unsigned char next = static_cast<unsigned char>(text[i + k]);
    if ((next & 0xC0) != 0x80) {
      *code = 0xFFFD;
      return 1;
    }
    value = (value << 6) | (next & 0x3F);
  }
  *code = value;
  return length;
}

// Unicode "format" characters (Cf) that reorder or hide text: bidi
// overrides and isolates, zero-width marks, the BOM, the soft hyphen.
bool hidden_format(unsigned code) {
  return code == 0x00AD || code == 0x061C || code == 0x180E || (code >= 0x200B && code <= 0x200F) ||
         (code >= 0x202A && code <= 0x202E) || (code >= 0x2060 && code <= 0x2064) ||
         (code >= 0x2066 && code <= 0x206F) || code == 0xFEFF || (code >= 0xFFF9 && code <= 0xFFFB);
}

// Cuts text to at most limit bytes without splitting a UTF-8 sequence.
std::string utf8_cut(const std::string& text, std::size_t limit) {
  if (text.size() <= limit) {
    return text;
  }
  std::size_t end = 0;
  for (std::size_t i = 0; i < text.size();) {
    unsigned code = 0;
    const std::size_t step = utf8_step(text, i, &code);
    if (i + step > limit) {
      break;
    }
    i += step;
    end = i;
  }
  return text.substr(0, end);
}

constexpr std::size_t kNameMax = 255;

}  // namespace

std::string bluetooth_receive_name(const std::string& offered) {
  // Only the last path part counts: "../../.bashrc" offers ".bashrc".
  const auto slash = offered.find_last_of("/\\");
  const std::string offered_name = slash == std::string::npos ? offered : offered.substr(slash + 1);
  std::string name;
  for (std::size_t i = 0; i < offered_name.size();) {
    unsigned code = 0;
    const std::size_t step = utf8_step(offered_name, i, &code);
    if (code == '/' || code == '\\' || code < 0x20 || code == 0x7F || code == 0xFFFD) {
      name.push_back('_');
    } else if (!hidden_format(code)) {
      name.append(offered_name, i, step);
    }
    i += step;
  }
  while (!name.empty() && (name.front() == '.' || name.front() == ' ')) {
    name.erase(name.begin());
  }
  if (name.empty()) {
    name = "Bluetooth file";
  }
  return name;
}

namespace {

void split_name(const std::string& name, std::string* stem, std::string* extension) {
  *stem = name;
  extension->clear();
  const auto dot = name.rfind('.');
  if (dot != std::string::npos && dot > 0 && name.size() - dot <= 16) {
    *stem = name.substr(0, dot);
    *extension = name.substr(dot);
  }
}

// "stem (n).ext", shortened so the whole leaf fits in NAME_MAX bytes.
std::string numbered_leaf(const std::string& stem, const std::string& extension, int number) {
  const std::string suffix = number == 0 ? std::string() : " (" + std::to_string(number) + ")";
  const std::size_t room = kNameMax - suffix.size() - extension.size();
  return utf8_cut(stem, room) + suffix + extension;
}

}  // namespace

std::string bluetooth_receive_path(const std::string& directory, const std::string& offered_name) {
  std::string stem;
  std::string extension;
  split_name(bluetooth_receive_name(offered_name), &stem, &extension);
  std::string base = directory;
  while (base.size() > 1 && base.back() == '/') {
    base.pop_back();
  }
  // lstat, not stat: a dangling symlink is taken, never written through.
  struct stat info {};
  for (int number = 0; number < 1000; ++number) {
    const std::string candidate = base + "/" + numbered_leaf(stem, extension, number);
    if (::lstat(candidate.c_str(), &info) != 0 && errno == ENOENT) {
      return candidate;
    }
  }
  return {};
}

bool bluetooth_reserve_receive_path(const std::string& directory, const std::string& offered_name,
                                    std::string* path, std::string* error) {
  path->clear();
  if (::mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
    *error = "Could not create " + directory + ".";
    return false;
  }
  char* resolved = ::realpath(directory.c_str(), nullptr);
  if (resolved == nullptr) {
    *error = "Could not open " + directory + ".";
    return false;
  }
  const std::string base = resolved;
  std::free(resolved);
  const int folder = ::open(base.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (folder < 0) {
    *error = "Could not open " + base + ".";
    return false;
  }
  std::string stem;
  std::string extension;
  split_name(bluetooth_receive_name(offered_name), &stem, &extension);
  for (int number = 0; number < 1000; ++number) {
    const std::string leaf = numbered_leaf(stem, extension, number);
    // The leaf has no slash, so it stays in the folder; O_EXCL|O_NOFOLLOW
    // refuses any existing name, symlinks included, and reserves ours.
    const int fd = ::openat(folder, leaf.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) {
      ::close(fd);
      ::close(folder);
      *path = base + "/" + leaf;
      return true;
    }
    if (errno != EEXIST && errno != ELOOP) {
      break;
    }
  }
  ::close(folder);
  *error = "There is no free file name for that file in " + base + ".";
  return false;
}

std::string bluetooth_plain_error(const std::string& raw) {
  auto has = [&raw](const char* part) { return raw.find(part) != std::string::npos; };
  if (raw.empty()) {
    return raw;
  }
  if (has("Spawn.") || has("ServiceUnknown") || has("NameHasNoOwner") || has("not provided by any") ||
      has("was not provided") || has("Connection refused") || has("org.freedesktop.DBus.Error.NoReply") ||
      has("UnknownObject") || has("No such interface") || has("UnknownMethod")) {
    return "Bluetooth is off or not available. Turn on the Bluetooth service or plug in an adapter, then try again.";
  }
  if (has("org.bluez.Error.NotReady") || has("Resource Not Ready")) {
    return "Bluetooth is turned off. Turn on Powered first.";
  }
  if (has("org.bluez.Error.InProgress") || has("Operation already in progress")) {
    return "Bluetooth is already busy with that device. Wait a moment and try again.";
  }
  if (has("org.bluez.Error.AlreadyConnected")) {
    return "That device is already connected.";
  }
  if (has("org.bluez.Error.DoesNotExist") || has("Does Not Exist")) {
    return "That device is no longer known to this computer.";
  }
  if (has("org.bluez.Error.NotAvailable") || has("NotSupported") || has("Not supported") ||
      has("profile-unavailable")) {
    return "That device does not offer this.";
  }
  if (has("Timeout") || has("Timed out") || has("timed out") || has("page-timeout") || has("br-connection") ||
      has("le-connection") || has("Host is down") || has("org.bluez.Error.Failed")) {
    return "The device did not answer. Make sure it is on and nearby, then try again.";
  }
  if (has("AuthenticationCanceled") || has("AuthenticationRejected")) {
    return "Pairing was canceled.";
  }
  if (has("AuthenticationFailed")) {
    return "Pairing failed. Check the code on both devices and try again.";
  }
  if (has("GDBus.Error:") || has("org.bluez.") || has("org.freedesktop.")) {
    return "Bluetooth could not do that. Try again, or turn Bluetooth off and on.";
  }
  return raw;
}

std::string bluetooth_device_kind(const std::string& icon) {
  if (icon == "phone" || icon == "smartphone") {
    return "Phone";
  }
  if (icon == "audio-headset") {
    return "Headset";
  }
  if (icon == "audio-headphones") {
    return "Headphones";
  }
  if (icon == "audio-speakers" || icon == "audio-card") {
    return "Speaker";
  }
  if (icon == "input-keyboard") {
    return "Keyboard";
  }
  if (icon == "input-mouse") {
    return "Mouse";
  }
  if (icon == "input-gaming") {
    return "Game controller";
  }
  if (icon == "input-tablet") {
    return "Tablet";
  }
  if (icon == "computer") {
    return "Computer";
  }
  if (icon == "printer") {
    return "Printer";
  }
  return "Device";
}

bool bluetooth_offers_send(const BtDevice& device) {
  if (bluetooth_can_receive_files(device)) {
    return true;
  }
  if (!device.uuids.empty()) {
    return false;  // it told us its services, and Object Push is not one
  }
  return device.icon.rfind("audio-", 0) != 0 && device.icon.rfind("input-", 0) != 0 && device.icon != "printer";
}

std::string bluetooth_service_name(const std::string& uuid) {
  std::string lower = uuid;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  struct Known {
    const char* prefix;
    const char* name;
  };
  const Known known[] = {{"0000110a-", "audio from this computer (A2DP source)"},
                         {"0000110b-", "audio playback (A2DP)"},
                         {"0000110c-", "remote control (AVRCP)"},
                         {"0000110e-", "remote control (AVRCP)"},
                         {"00001108-", "headset audio"},
                         {"0000111e-", "hands-free audio"},
                         {"0000111f-", "hands-free audio gateway"},
                         {"00001124-", "keyboard, mouse, or game controller (HID)"},
                         {"00001105-", "file transfer (Object Push)"},
                         {"00001106-", "file browsing (FTP)"},
                         {"00001115-", "network access (PANU)"},
                         {"00001116-", "network access (NAP)"},
                         {"0000112f-", "phone book (PBAP)"},
                         {"00001132-", "messages (MAP)"}};
  for (const auto& item : known) {
    if (lower.rfind(item.prefix, 0) == 0) {
      return item.name;
    }
  }
  return uuid;
}

}  // namespace lcos
