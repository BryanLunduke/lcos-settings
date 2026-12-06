// SPDX-License-Identifier: GPL-3.0-or-later

#include "application.hpp"
#include "i18n.hpp"

#include <clocale>
#include "bt_agent_app.hpp"
#include "logic/page_ids.hpp"

#include <glib.h>

#include <string>
#include <vector>

int main(int argc, char* argv[]) {
  // Message catalogues: /usr/share/locale/<lang>/LC_MESSAGES/lcos-settings.mo
  setlocale(LC_ALL, "");
  bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
  textdomain(GETTEXT_PACKAGE);
  g_set_prgname("lcos-settings");
  g_set_application_name("LCOS Command Center");
  if (g_getenv("GDK_BACKEND") == nullptr) {
    g_setenv("GDK_BACKEND", "x11", FALSE);
  }
  // The pairing agent is its own application id so one runs per session
  // next to any number of Command Center windows.
  std::vector<std::string> args(argv, argv + argc);
  if (lcos::parse_command_line(args).bt_agent) {
    return lcos::run_bluetooth_agent(argc, argv);
  }
  auto app = lcos::Application::create();
  return app->run(argc, argv);
}
