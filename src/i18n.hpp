// SPDX-License-Identifier: GPL-3.0-or-later
// gettext for Command Center (CODE-REVIEW #30, TEST-PASS M11).
//
// Strings marked with _() (and ngettext for counts) go into
// po/lcos-settings.pot. English is the only catalogue in 1.1; a .po added
// to po/LINGUAS is built and installed by Meson with no code change.
#ifndef LCOS_I18N_HPP
#define LCOS_I18N_HPP

#ifndef GETTEXT_PACKAGE
#define GETTEXT_PACKAGE "lcos-settings"
#endif
#include <glib/gi18n.h>

#endif
