// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_BLUETOOTH_MODEL_HPP
#define LCOS_LOGIC_BLUETOOTH_MODEL_HPP

#include <string>
#include <utility>
#include <vector>

namespace lcos {

struct BtAdapter {
  std::string path;
  std::string name;
  std::string address;
  bool powered = false;
  bool discoverable = false;
  // Seconds; 0 keeps the adapter visible until it is turned off.
  unsigned discoverable_timeout = 180;
};

struct BtDevice {
  std::string path;
  std::string name;
  std::string address;
  std::string icon;
  bool paired = false;
  bool connected = false;
  bool trusted = false;
  std::vector<std::string> uuids;
};

struct BtSnapshot {
  bool service = false;
  std::string error;
  bool adapter = false;
  BtAdapter adapter_info;
  std::vector<BtDevice> devices;
};

// BlueZ Icon values are freedesktop icon names. Unknown values use bluetooth.
std::string bluetooth_device_icon(const std::string& icon);
std::string bluetooth_device_status(const BtDevice& device);

// The DiscoverableTimeout choices on the page, in seconds, with labels.
std::vector<std::pair<unsigned, std::string>> discoverable_timeout_choices();
std::string discoverable_timeout_label(unsigned seconds);
// Empty when BlueZ will take the name (1 to 248 bytes, no control characters).
std::string bluetooth_alias_error(const std::string& alias);
// The device advertises OBEX Object Push (it can receive files).
bool bluetooth_can_receive_files(const BtDevice& device);
// 6 digits with leading zeros, as BlueZ expects a passkey to be shown.
std::string bluetooth_passkey_text(unsigned passkey);
// A legacy PIN is 1 to 16 characters.
bool bluetooth_pin_ok(const std::string& pin);
// A numeric passkey is 0 to 999999.
bool bluetooth_passkey_parse(const std::string& text, unsigned& passkey);
// A path in directory for an incoming file that does not overwrite one:
// "photo.jpg", then "photo (1).jpg". Slashes and leading dots are removed
// from the sender's name.
// Bidi overrides, zero-width marks and DEL are removed; the name is cut to
// 255 bytes on a UTF-8 boundary, keeping the extension. Taken names are
// checked with lstat, so a dangling symlink is never chosen. Empty when
// 1000 names are taken.
std::string bluetooth_receive_path(const std::string& directory, const std::string& offered_name);
// The sender's name made safe to show and to save (no path parts).
std::string bluetooth_receive_name(const std::string& offered_name);
// Resolves directory (realpath) and creates the file there with
// O_CREAT|O_EXCL|O_NOFOLLOW, so the name is ours before obexd writes it and
// nothing outside the folder can be reached through a symlink.
bool bluetooth_reserve_receive_path(const std::string& directory, const std::string& offered_name,
                                    std::string* path, std::string* error);
// A plain sentence for a BlueZ or D-Bus error (never "GDBus.Error:…").
std::string bluetooth_plain_error(const std::string& raw);
// "Phone", "Headset", "Keyboard"… from the BlueZ Icon, "Device" otherwise.
std::string bluetooth_device_kind(const std::string& icon);
// Offer "Send file…": the device lists Object Push, or lists nothing and
// is not an audio or input device.
bool bluetooth_offers_send(const BtDevice& device);
// Friendly text for a Bluetooth service UUID in an AuthorizeService prompt.
std::string bluetooth_service_name(const std::string& uuid);

}  // namespace lcos

#endif
