// SPDX-License-Identifier: GPL-3.0-or-later
// Fixes from the 2026-12-06 review of Command Center 1.1.0-5.

#include "logic/bluetooth_model.hpp"
#include "logic/page_ids.hpp"

#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const char* file, int line, const char* text) {
  if (!condition) {
    std::cerr << file << ":" << line << "  " << text << "\n";
    ++failures;
  }
}

#define EXPECT(cond) expect((cond), __FILE__, __LINE__, #cond)

// CODE-REVIEW #27 (lcos-settings part): nm-connection-editor --edit=UUID
// is redirected to --page=network --connection=UUID.
void test_connection_argument() {
  auto line = lcos::parse_command_line({"lcos-settings", "--page=network", "--connection=abc-123"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "abc-123");
  line = lcos::parse_command_line({"lcos-settings", "--connection", "def-456", "--page", "network"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "def-456");
  line = lcos::parse_command_line({"lcos-settings", "--connection=ghi"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "ghi");
  line = lcos::parse_command_line({"lcos-settings", "--connection"});
  EXPECT(line.connection.empty());
  line = lcos::parse_command_line({"lcos-settings", "--page=sound"});
  EXPECT(line.connection.empty());
  EXPECT(line.page == "sound");
}

// CODE-REVIEW #8 / TEST-PASS M-receive: a received file never follows a
// symlink out of the receive folder, and names are cleaned and capped.
void test_receive_confinement() {
  char tmpl[] = "/tmp/lcos-recv-XXXXXX";
  const char* base = g_mkdtemp(tmpl);
  EXPECT(base != nullptr);
  if (base == nullptr) {
    return;
  }
  const std::string dir = std::string(base) + "/Bluetooth";
  const std::string outside = std::string(base) + "/outside.txt";
  g_mkdir_with_parents(dir.c_str(), 0700);
  // A dangling symlink named like the offered file.
  EXPECT(symlink(outside.c_str(), (dir + "/notes.txt").c_str()) == 0);
  EXPECT(lcos::bluetooth_receive_path(dir, "notes.txt") == dir + "/notes (1).txt");
  std::string path;
  std::string error;
  EXPECT(lcos::bluetooth_reserve_receive_path(dir, "notes.txt", &path, &error));
  EXPECT(path == dir + "/notes (1).txt");
  struct stat info {};
  EXPECT(lstat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode));
  EXPECT(access(outside.c_str(), F_OK) != 0);
  // Paths and parent references are stripped to one leaf.
  EXPECT(lcos::bluetooth_receive_name("../../.bashrc") == "bashrc");
  EXPECT(lcos::bluetooth_receive_name("a/b\\c.txt").find('/') == std::string::npos);
  // Bidi overrides and zero-width characters are removed.
  EXPECT(lcos::bluetooth_receive_name("photo\xE2\x80\xAEgpj.exe") == "photogpj.exe");
  EXPECT(lcos::bluetooth_receive_name("a\xE2\x80\x8B" "b.txt") == "ab.txt");
  // A 300-byte name fits the 255-byte file-name limit with its extension.
  const std::string long_name = std::string(300, 'x') + ".jpg";
  std::string capped;
  EXPECT(lcos::bluetooth_reserve_receive_path(dir, long_name, &capped, &error));
  const std::string leaf = capped.substr(capped.rfind('/') + 1);
  EXPECT(leaf.size() <= 255);
  EXPECT(leaf.size() > 4 && leaf.compare(leaf.size() - 4, 4, ".jpg") == 0);
  // The receive folder itself being a symlink to elsewhere is resolved,
  // and the file is created inside the real folder.
  const std::string real = std::string(base) + "/real";
  g_mkdir_with_parents(real.c_str(), 0700);
  const std::string link = std::string(base) + "/link";
  EXPECT(symlink(real.c_str(), link.c_str()) == 0);
  std::string through;
  EXPECT(lcos::bluetooth_reserve_receive_path(link, "a.txt", &through, &error));
  EXPECT(through == real + "/a.txt");
  // Clean up.
  for (const std::string& f : {path, capped, dir + "/notes.txt", through, link}) {
    g_unlink(f.c_str());
  }
  g_rmdir(dir.c_str());
  g_rmdir(real.c_str());
  g_rmdir(base);
}

// TEST-PASS H5: bluetoothd being down reads in plain English.
void test_bluetooth_plain_errors() {
  const std::string down = lcos::bluetooth_plain_error(
      "GDBus.Error:org.freedesktop.DBus.Error.ServiceUnknown: The name org.bluez was not provided by any .service files");
  EXPECT(down.find("GDBus") == std::string::npos);
  EXPECT(down.find("Bluetooth is off or not available") != std::string::npos);
  const std::string spawn = lcos::bluetooth_plain_error(
      "GDBus.Error:org.freedesktop.DBus.Error.Spawn.ChildExited: Process org.bluez exited with status 1");
  EXPECT(spawn == down);
  EXPECT(lcos::bluetooth_plain_error("GDBus.Error:org.bluez.Error.InProgress: Operation already in progress")
             .find("GDBus") == std::string::npos);
}

}  // namespace

int run_review_logic_tests() {
  failures = 0;
  test_connection_argument();
  test_receive_confinement();
  test_bluetooth_plain_errors();
  return failures;
}
