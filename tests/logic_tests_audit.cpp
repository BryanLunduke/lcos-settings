// SPDX-License-Identifier: GPL-3.0-or-later
// Regression checks for the Command Center 1.1 audit.

#include "logic/atomic_file.hpp"
#include "logic/display_layout.hpp"
#include "logic/helper_status.hpp"
#include "logic/mime_files.hpp"
#include "logic/network_model.hpp"
#include "logic/process_io.hpp"
#include "logic/system_model.hpp"

#include <glib.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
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

  {
    const std::string link_dir = temp_dir();
    check(!link_dir.empty(), "symlink temp dir");
    const std::string dest = link_dir + "/localtime";
    check(symlink("/usr/share/zoneinfo/UTC", dest.c_str()) == 0, "seed localtime symlink");
    std::string error;
    check(lcos::replace_symlink(dest, "/usr/share/zoneinfo/Etc/UTC", &error),
          "replace_symlink swaps the destination");
    char target[256] = {};
    const ssize_t n = readlink(dest.c_str(), target, sizeof(target) - 1);
    check(n > 0 && std::string(target, static_cast<std::size_t>(n)) == "/usr/share/zoneinfo/Etc/UTC",
          "replace_symlink leaves the new target in place");
    struct stat st {};
    check(lstat(dest.c_str(), &st) == 0 && S_ISLNK(st.st_mode),
          "replace_symlink never leaves the destination missing");
    g_unlink(dest.c_str());
    g_rmdir(link_dir.c_str());
  }

  {
    const pid_t child = fork();
    check(child >= 0, "fork for waitpid_retry");
    if (child == 0) {
      _exit(0);
    }
    int status = 0;
    const pid_t waited = lcos::waitpid_retry(child, &status, 0);
    check(waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "waitpid_retry reaps a finished child");
  }

  {
    const lcos::CaptureResult captured = lcos::capture_command({"printf", "locale-a\\n"});
    check(captured.ok && captured.output.find("locale-a") != std::string::npos,
          "capture_command reads a short command");
    const lcos::CaptureResult missing = lcos::capture_command({"lcos-no-such-capture-command"});
    check(!missing.ok, "capture_command fails when the program cannot run");
    const lcos::CaptureResult capped = lcos::capture_command({"yes", "overflow"}, 64);
    check(!capped.ok, "capture_command fails when output exceeds the size cap");
  }

  check(lcos::authentication_was_dismissed("Authentication was dismissed."),
        "pkexec dismissal is recognized");
  check(!lcos::authentication_was_dismissed("Authentication was denied."),
        "a denied password is not treated as dismissal");

  const std::string injected = lcos::autostart_desktop_text(
      "Safe\nExec=/tmp/pwn", "note\rHidden=true", "ok\nName=evil", false, 0);
  check(injected.find("\nExec=/tmp/pwn") == std::string::npos,
        "autostart_desktop_text strips a newline that would inject Exec");
  check(injected.find("\nHidden=true") == std::string::npos,
        "autostart_desktop_text strips a carriage return that would inject Hidden");
  check(injected.find("\nName=evil") == std::string::npos,
        "autostart_desktop_text strips a newline that would inject Name");
  check(injected.find("Name=SafeExec=/tmp/pwn\n") != std::string::npos,
        "autostart_desktop_text keeps the sanitized name on one line");
  check(injected.find("Exec=okName=evil\n") != std::string::npos,
        "autostart_desktop_text keeps the sanitized command on one line");

  const char* wg_ok =
      "[Interface]\nPrivateKey = abc=\nAddress = 10.8.0.2/32\nListenPort = 51820\n"
      "[Peer]\nPublicKey = def=\nAllowedIPs = 0.0.0.0/0\nPersistentKeepalive = 25\n";
  const lcos::VpnFile wg_good = lcos::parse_vpn_file(wg_ok, "tunnel.conf");
  check(wg_good.kind == lcos::VpnKind::WireGuard, "a WireGuard file with in-range ports parses");
  check(wg_good.wireguard.listen_port == 51820, "ListenPort 51820 is kept");
  check(wg_good.wireguard.peers.size() == 1 && wg_good.wireguard.peers[0].keepalive == 25,
        "PersistentKeepalive 25 is kept");
  const lcos::VpnFile wg_zero = lcos::parse_vpn_file(
      "[Interface]\nPrivateKey = abc=\nAddress = 10.8.0.2/32\nListenPort = 0\n"
      "[Peer]\nPublicKey = def=\nAllowedIPs = 0.0.0.0/0\nPersistentKeepalive = 0\n",
      "tunnel.conf");
  check(wg_zero.kind == lcos::VpnKind::WireGuard, "ListenPort 0 and keepalive 0 stay valid");

  const lcos::VpnFile wg_neg_port = lcos::parse_vpn_file(
      "[Interface]\nPrivateKey = abc=\nAddress = 10.8.0.2/32\nListenPort = -1\n"
      "[Peer]\nPublicKey = def=\nAllowedIPs = 0.0.0.0/0\n",
      "tunnel.conf");
  check(wg_neg_port.kind == lcos::VpnKind::Unknown, "a negative WireGuard ListenPort is rejected");
  check(wg_neg_port.error.find("listen port") != std::string::npos,
        "a negative ListenPort reports a parse error");
  const lcos::VpnFile wg_big_port = lcos::parse_vpn_file(
      "[Interface]\nPrivateKey = abc=\nAddress = 10.8.0.2/32\nListenPort = 65536\n"
      "[Peer]\nPublicKey = def=\nAllowedIPs = 0.0.0.0/0\n",
      "tunnel.conf");
  check(wg_big_port.kind == lcos::VpnKind::Unknown, "ListenPort above 65535 is rejected");
  const lcos::VpnFile wg_neg_keep = lcos::parse_vpn_file(
      "[Interface]\nPrivateKey = abc=\nAddress = 10.8.0.2/32\n"
      "[Peer]\nPublicKey = def=\nAllowedIPs = 0.0.0.0/0\nPersistentKeepalive = -5\n",
      "tunnel.conf");
  check(wg_neg_keep.kind == lcos::VpnKind::Unknown, "a negative PersistentKeepalive is rejected");
  check(wg_neg_keep.error.find("keepalive") != std::string::npos,
        "a negative PersistentKeepalive reports a parse error");
  const lcos::VpnFile wg_big_keep = lcos::parse_vpn_file(
      "[Interface]\nPrivateKey = abc=\nAddress = 10.8.0.2/32\n"
      "[Peer]\nPublicKey = def=\nAllowedIPs = 0.0.0.0/0\nPersistentKeepalive = 70000\n",
      "tunnel.conf");
  check(wg_big_keep.kind == lcos::VpnKind::Unknown, "PersistentKeepalive above 65535 is rejected");

  const std::string ini = "[Default Applications]\ntext/html=firefox.desktop\n";
  const std::string injected_ini = lcos::ini_assign(
      ini, "Default Applications", "text/html", "evil.desktop\ntext/plain=pwn.desktop");
  check(injected_ini == ini, "ini_assign rejects a value that contains a newline");
  const std::string injected_key =
      lcos::ini_assign(ini, "Default Applications", "text/html\nX-Injected", "x.desktop");
  check(injected_key == ini, "ini_assign rejects a key that contains a newline");
  const std::string injected_group =
      lcos::ini_assign(ini, "Default Applications]\n[Evil", "text/html", "x.desktop");
  check(injected_group == ini, "ini_assign rejects a group that contains a newline");
  const std::string assigned =
      lcos::ini_assign(ini, "Added Associations", "text/html", "firefox.desktop;");
  check(lcos::ini_lookup(assigned, "Added Associations", "text/html") == "firefox.desktop;",
        "ini_assign still writes a normal key");

  const std::string duplicated =
      "LANG=en_US.UTF-8\nLANG=de_DE.UTF-8\nLC_TIME=en_GB.UTF-8\nLC_TIME=fr_FR.UTF-8\nLANGUAGE=en\n";
  const std::string deduped =
      lcos::locale_file_with_values(duplicated, "C.UTF-8", "ja_JP.UTF-8", "", "");
  int lang_lines = 0;
  int time_lines = 0;
  std::string locale_line;
  for (std::size_t i = 0; i <= deduped.size(); ++i) {
    if (i == deduped.size() || deduped[i] == '\n') {
      if (locale_line.compare(0, 5, "LANG=") == 0) {
        ++lang_lines;
      }
      if (locale_line.compare(0, 8, "LC_TIME=") == 0) {
        ++time_lines;
      }
      locale_line.clear();
    } else {
      locale_line.push_back(deduped[i]);
    }
  }
  check(lang_lines == 1, "locale_file_with_values keeps one LANG line");
  check(time_lines == 1, "locale_file_with_values keeps one LC_TIME line");
  check(deduped.find("LANG=C.UTF-8") != std::string::npos, "the remaining LANG line is the new value");
  check(deduped.find("LC_TIME=ja_JP.UTF-8") != std::string::npos,
        "the remaining LC_TIME line is the new value");
  check(deduped.find("LANGUAGE=en") != std::string::npos, "unrelated locale keys stay");

  int width = 0;
  int height = 0;
  check(lcos::parse_resolution("1920x1080", width, height) && width == 1920 && height == 1080,
        "parse_resolution accepts a plain WIDTHxHEIGHT");
  check(lcos::parse_resolution(" 1920x1080 ", width, height) && width == 1920 && height == 1080,
        "parse_resolution trims surrounding whitespace");
  check(!lcos::parse_resolution("1920x1080;rm -rf /", width, height),
        "parse_resolution rejects trailing garbage");
  check(!lcos::parse_resolution("1920x1080i", width, height),
        "parse_resolution rejects a trailing marker");
  check(!lcos::parse_resolution("1920x1080 extra", width, height),
        "parse_resolution rejects a trailing word");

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
