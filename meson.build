project(
  'lcos-settings',
  'cpp',
  version: '1.1.0',
  license: 'GPL-3.0-or-later',
  meson_version: '>=0.56.0',
  default_options: [
    'cpp_std=c++17',
    'warning_level=2',
    'werror=false',
  ],
)

gtkmm_dep = dependency('gtkmm-3.0', version: '>=3.24')
xfconf_dep = dependency('libxfconf-0')
pulse_dep = dependency('libpulse')
pulse_glib_dep = dependency('libpulse-mainloop-glib')
x11_dep = dependency('x11')
xrandr_dep = dependency('xrandr')
xi_dep = dependency('xi')
glib_dep = dependency('glib-2.0')
sigc_dep = dependency('sigc++-2.0')
libcrypt_dep = dependency('libcrypt')
cups_dep = dependency('cups')
nm_dep = dependency('libnm')

# gettext (CODE-REVIEW #30): catalogues under po/, English only for 1.1.
add_project_arguments(
  '-DGETTEXT_PACKAGE="lcos-settings"',
  '-DLOCALEDIR="' + (get_option('prefix') / get_option('localedir')) + '"',
  language: 'cpp',
)
subdir('po')

lcos_inc = include_directories('src')

# Real Lunduke Terminal captures for the Terminal page previews.
add_project_arguments(
  '-DLCOS_TERMINAL_PREVIEW_DIR="' + (get_option('prefix') / get_option('datadir') / 'lcos-settings' / 'terminal-previews') + '"',
  language: 'cpp',
)

logic_lib = static_library(
  'lcos_logic',
  files(
    'src/logic/names.cpp',
    'src/logic/display_layout.cpp',
    'src/logic/shortcuts.cpp',
    'src/logic/themes.cpp',
    'src/logic/dark_style.cpp',
    'src/logic/xkb_rules.cpp',
    'src/logic/backdrop.cpp',
    'src/logic/power.cpp',
    'src/logic/mime_files.cpp',
    'src/logic/wm_shortcuts.cpp',
    'src/logic/system_model.cpp',
    'src/logic/host_info.cpp',
    'src/logic/button_layout.cpp',
    'src/logic/notify_log.cpp',
    'src/logic/locales.cpp',
    'src/logic/atomic_file.cpp',
    'src/logic/process_io.cpp',
    'src/logic/helper_status.cpp',
    'src/logic/advanced_tools.cpp',
    'src/logic/font_spec.cpp',
    'src/logic/rollback_journal.cpp',
    'src/logic/printers.cpp',
    'src/logic/bluetooth_model.cpp',
    'src/logic/panel_model.cpp',
    'src/logic/network_model.cpp',
    'src/logic/page_ids.cpp',
    'src/logic/ui_copy.cpp',
    'src/logic/terminal_settings.cpp',
  ),
  include_directories: lcos_inc,
  dependencies: glib_dep,
)

backend_sources = files(
  'src/backends/xfconf_store.cpp',
  'src/backends/xrandr_backend.cpp',
  'src/backends/pointer_backend.cpp',
  'src/backends/pulse_client.cpp',
  'src/backends/upower_client.cpp',
  'src/backends/priv_client.cpp',
  'src/backends/cups_client.cpp',
  'src/backends/nm_client.cpp',
  'src/backends/nm_build.cpp',
  'src/backends/bluez_client.cpp',
  'src/backends/bt_agent.cpp',
)

page_sources = files(
    'src/pages/overview_page.cpp',
    'src/pages/display_page.cpp',
  'src/pages/desktop_page.cpp',
  'src/pages/appearance_page.cpp',
  'src/pages/power_page.cpp',
  'src/pages/keyboard_page.cpp',
  'src/pages/mouse_page.cpp',
  'src/pages/sound_page.cpp',
  'src/pages/software_page.cpp',
  'src/pages/window_page.cpp',
  'src/pages/window_tweaks_page.cpp',
  'src/pages/notifications_page.cpp',
  'src/pages/media_page.cpp',
  'src/pages/accessibility_page.cpp',
  'src/pages/datetime_page.cpp',
  'src/pages/language_page.cpp',
  'src/pages/users_page.cpp',
  'src/pages/startup_page.cpp',
  'src/pages/printers_page.cpp',
  'src/pages/network_page.cpp',
  'src/pages/network_dialogs.cpp',
  'src/pages/printer_dialogs.cpp',
  'src/pages/bluetooth_page.cpp',
  'src/pages/panel_page.cpp',
  'src/pages/terminal_page.cpp',
  'src/main_window.cpp',
  'src/application.cpp',
  'src/bt_agent_app.cpp',
  'src/display_minimal.cpp',
)

app_deps = [gtkmm_dep, xfconf_dep, pulse_dep, pulse_glib_dep, x11_dep, xrandr_dep, xi_dep, glib_dep, cups_dep, nm_dep]

lcos_settings_priv = executable(
  'lcos-settings-priv',
  files('src/privileged/lcos-settings-priv.cpp'),
  link_with: logic_lib,
  include_directories: lcos_inc,
  dependencies: libcrypt_dep,
  install: true,
  install_dir: get_option('libexecdir'),
)

lcos_settings = executable(
  'lcos-settings',
  files('src/main.cpp', 'src/widgets/drawn_controls.cpp'),
  backend_sources,
  page_sources,
  link_with: logic_lib,
  include_directories: lcos_inc,
  dependencies: app_deps,
  install: true,
)

logic_tests = executable(
  'lcos-settings-logic-tests',
  files('tests/logic_tests.cpp', 'tests/logic_tests_11.cpp', 'tests/logic_tests_polish.cpp',
        'tests/logic_tests_review.cpp',
        'tests/logic_tests_dark_style.cpp',
        'tests/logic_tests_terminal.cpp',
        'tests/logic_tests_audit.cpp',
        'src/backends/nm_build.cpp'),
  link_with: logic_lib,
  include_directories: lcos_inc,
  dependencies: [glib_dep, nm_dep],
)

session_tests = executable(
  'lcos-settings-session-tests',
  files('tests/session_tests.cpp'),
  backend_sources,
  link_with: logic_lib,
  include_directories: lcos_inc,
  dependencies: [xfconf_dep, pulse_dep, pulse_glib_dep, x11_dep, xrandr_dep, xi_dep, glib_dep, sigc_dep, cups_dep, nm_dep],
)

test('logic', logic_tests, args: [], env: ['LCOS_SOURCE_ROOT=' + meson.current_source_dir()])

run_session = find_program('tests/run-session.sh')
# Forces the missing-SVG check fallback and checks it never writes to the cache.
test(
  'check-fallback',
  run_session,
  args: [find_program('tests/run-check-fallback.sh'), lcos_settings],
  timeout: 120,
)

test(
  'session',
  run_session,
  args: [session_tests],
  timeout: 180,
)

ui_tests = executable(
  'lcos-settings-ui-tests',
  files('tests/ui_tests.cpp', 'src/widgets/drawn_controls.cpp'),
  backend_sources,
  page_sources,
  link_with: logic_lib,
  include_directories: lcos_inc,
  dependencies: app_deps,
)

# 1920×1200 is the scale-2 case. The binary runs once at scale 1 and once
# with GDK_SCALE=2, so focus, mnemonics, and page width are all checked.
test(
  'ui',
  run_session,
  args: [ui_tests],
  env: ['LCOS_XVFB_SCREEN=1920x1200x24'],
  timeout: 480,
)

service_tests = executable(
  'lcos-settings-service-tests',
  files('tests/service_tests.cpp', 'tests/service_tests_bluetooth.cpp'),
  backend_sources,
  link_with: logic_lib,
  include_directories: lcos_inc,
  dependencies: app_deps,
)

# NetworkManager and BlueZ through python-dbusmock on a private bus, and CUPS
# through a private cupsd with a mock IPP Everywhere printer. Parts whose
# tools are missing are skipped (see tests/run-services.sh).
test(
  'services',
  find_program('tests/run-services.sh'),
  args: [service_tests],
  timeout: 180,
)

install_data(
  'data/org.lunduke.LcosSettings.desktop',
  install_dir: join_paths(get_option('datadir'), 'applications'),
)

# The Bluetooth pairing and file agent (lcos-settings --bt-agent) runs for the
# whole XFCE session, in place of blueman-applet.
install_data(
  'data/org.lunduke.LcosSettings.BluetoothAgent.desktop',
  install_dir: join_paths(get_option('sysconfdir'), 'xdg', 'autostart'),
)

install_data(
  'data/org.lunduke.LcosSettings.metainfo.xml',
  install_dir: join_paths(get_option('datadir'), 'metainfo'),
)

priv_paths = configuration_data()
priv_paths.set('LIBEXECDIR', join_paths(get_option('prefix'), get_option('libexecdir')))
priv_paths.set('BINDIR', join_paths(get_option('prefix'), get_option('bindir')))

configure_file(
  input: 'data/org.lunduke.lcos-settings.policy.in',
  output: 'org.lunduke.lcos-settings.policy',
  configuration: priv_paths,
  install: true,
  install_dir: join_paths(get_option('datadir'), 'polkit-1/actions'),
)

foreach domain : ['system', 'accounts', 'locale']
  wrapper_conf = configuration_data()
  wrapper_conf.set('LIBEXECDIR', join_paths(get_option('prefix'), get_option('libexecdir')))
  wrapper_conf.set('DOMAIN', domain)
  configure_file(
    input: 'data/lcos-settings-priv-wrapper.in',
    output: 'lcos-settings-priv-' + domain,
    configuration: wrapper_conf,
    install: true,
    install_dir: get_option('libexecdir'),
    install_mode: 'rwxr-xr-x',
  )
endforeach

configure_file(
  input: 'data/lcos-xfce4-display-settings.in',
  output: 'lcos-xfce4-display-settings',
  configuration: priv_paths,
  install: true,
  install_dir: get_option('libexecdir'),
  install_mode: 'rwxr-xr-x',
)

# Terminal page previews: screenshots of Lunduke Terminal 1.1.0-4 (see
# data/terminal-previews/src/README.md for how they were captured).
install_subdir(
  'data/terminal-previews',
  install_dir: join_paths(get_option('datadir'), 'lcos-settings'),
  exclude_directories: ['src'],
)

app_icon_sizes = ['16', '22', '24', '32', '48', '64', '96', '128', '256', '512']
install_subdir(
  'data/themes/LCOS Clearlooks Dark',
  install_dir: join_paths(get_option('datadir'), 'themes'),
)

# Rendered by data/icons/src/render-icons.py. A missing file fails the build.
foreach size : app_icon_sizes
  install_data(
    'data/icons/hicolor/' + size + 'x' + size + '/apps/org.lunduke.LcosSettings.png',
    install_dir: join_paths(get_option('datadir'), 'icons/hicolor/' + size + 'x' + size + '/apps'),
  )
endforeach

install_data(
  'data/icons/hicolor/scalable/apps/org.lunduke.LcosSettings.svg',
  install_dir: join_paths(get_option('datadir'), 'icons/hicolor/scalable/apps'),
)
