# SPDX-License-Identifier: GPL-3.0-or-later
# "ninja -C builddir lcos-settings-pot" regenerates lcos-settings.pot;
# "ninja -C builddir lcos-settings-update-po" merges it into the .po files.
i18n = import('i18n')
i18n.gettext(meson.project_name(), preset: 'glib', args: ['--from-code=UTF-8', '--package-name=lcos-settings'])
