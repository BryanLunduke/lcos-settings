// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/bluetooth_model.hpp"

#include <sys/stat.h>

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
    return "A Bluetooth name can be at most 248 bytes.";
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

std::string bluetooth_receive_path(const std::string& directory, const std::string& offered_name) {
  std::string name;
  for (char character : offered_name) {
    if (character == '/' || character == '\\' || static_cast<unsigned char>(character) < 0x20) {
      name.push_back('_');
    } else {
      name.push_back(character);
    }
  }
  while (!name.empty() && (name.front() == '.' || name.front() == ' ')) {
    name.erase(name.begin());
  }
  if (name.empty()) {
    name = "Bluetooth file";
  }
  std::string stem = name;
  std::string extension;
  const auto dot = name.rfind('.');
  if (dot != std::string::npos && dot > 0) {
    stem = name.substr(0, dot);
    extension = name.substr(dot);
  }
  std::string base = directory;
  while (base.size() > 1 && base.back() == '/') {
    base.pop_back();
  }
  std::string candidate = base + "/" + name;
  struct stat info {};
  for (int number = 1; ::stat(candidate.c_str(), &info) == 0 && number < 1000; ++number) {
    candidate = base + "/" + stem + " (" + std::to_string(number) + ")" + extension;
  }
  return candidate;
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
