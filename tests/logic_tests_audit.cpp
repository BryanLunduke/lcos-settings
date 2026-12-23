// SPDX-License-Identifier: GPL-3.0-or-later
// Regression checks for the Command Center 1.1 audit.

#include "logic/atomic_file.hpp"
#include "logic/helper_status.hpp"
#include "logic/system_model.hpp"

#include <glib.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::cerr << "audit: " << what << "\n";
    ++failures;
  }
}

std::string temp_dir() {
  gchar* dir = g_dir_make_tmp("lcos-audit-XXXXXX", nullptr);
  std::string path = dir != nullptr ? dir : "";
  g_free(dir);
  return path;
}

}  // namespace

int run_audit_logic_tests() {
  failures = 0;

  check(lcos::touchpad_scroll_method({1, 0, 0}) == "two-finger",
        "two-finger scrolling is read from the first libinput bit");
  check(lcos::touchpad_scroll_method({0, 1, 0}) == "edge",
        "edge scrolling is read from the second libinput bit");
  check(lcos::touchpad_scroll_method({0, 0, 1}) == "button",
        "button scrolling is read from the third libinput bit");
  check(lcos::touchpad_scroll_method({0, 1, 1}) == "button",
        "button scrolling wins when edge and button are both set");
  check(lcos::touchpad_scroll_method({0, 0, 0}) == "none",
        "all-zero scroll bits mean no scrolling");
  check(lcos::touchpad_scroll_method({}) == "two-finger",
        "a missing scroll property keeps the two-finger default");

  const std::string root = temp_dir();
  check(!root.empty(), "audit temp dir");
  const std::string rc = root + "/rc2.d";
  g_mkdir_with_parents(rc.c_str(), 0700);
  {
    std::ofstream out(rc + "/S20chrony");
    out << "link\n";
  }
  check(lcos::sysv_dir_starts(rc, "chrony"), "SysV rcN.d start link enables chrony");
  check(!lcos::sysv_dir_starts(rc, "chronyd"), "chronyd is a different SysV service name");
  const std::string wants = root + "/wants";
  g_mkdir_with_parents(wants.c_str(), 0700);
  check(!lcos::systemd_wants_unit(wants, "chrony.service"),
        "an empty systemd wants dir does not enable chrony");
  {
    std::ofstream out(wants + "/chrony.service");
    out << "unit\n";
  }
  check(lcos::systemd_wants_unit(wants, "chrony.service"),
        "a systemd wants symlink or file enables chrony");

  signal(SIGPIPE, SIG_IGN);
  int sockets[2] = {-1, -1};
  check(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0, "socketpair for short-write check");
  if (sockets[0] >= 0) {
    close(sockets[0]);
    const std::string payload(64 * 1024, 'p');
    check(!lcos::write_all_fd(sockets[1], payload),
          "write_all_fd fails when the reader is gone and the payload cannot be written");
    close(sockets[1]);
  }

  int pipes[2] = {-1, -1};
  check(pipe(pipes) == 0, "pipe for full-write check");
  if (pipes[0] >= 0) {
    check(lcos::write_all_fd(pipes[1], "user:secret\n"), "write_all_fd writes a complete payload");
    close(pipes[1]);
    char buffer[32] = {};
    const ssize_t n = read(pipes[0], buffer, sizeof(buffer) - 1);
    check(n == 12 && std::string(buffer, static_cast<std::size_t>(n)) == "user:secret\n",
          "the helper payload arrives intact");
    close(pipes[0]);
  }

  check(lcos::authentication_was_dismissed("Authentication was dismissed."),
        "pkexec dismissal is recognized");
  check(!lcos::authentication_was_dismissed("Authentication was denied."),
        "a denied password is not treated as dismissal");

  const char* control = g_getenv("LCOS_SOURCE_ROOT");
  if (control != nullptr) {
    std::ifstream in(std::string(control) + "/debian/control");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    check(text.find("Breaks: lunduke-terminal (<< 1.1.0-4)") != std::string::npos,
          "debian/control keeps the lunduke-terminal Breaks");
    check(text.find("lunduke-terminal (>= 1.1.0-4)") != std::string::npos,
          "debian/control keeps the lunduke-terminal Recommends");
    check(text.find("pulseaudio | pipewire-pulse") != std::string::npos,
          "debian/control recommends PulseAudio or pipewire-pulse");
    check(text.find("xfce4-settings") != std::string::npos,
          "debian/control recommends xfce4-settings");
  }

  g_unlink((rc + "/S20chrony").c_str());
  g_rmdir(rc.c_str());
  g_unlink((wants + "/chrony.service").c_str());
  g_rmdir(wants.c_str());
  g_rmdir(root.c_str());

  if (failures != 0) {
    std::cerr << failures << " audit logic check(s) failed\n";
  }
  return failures;
}
