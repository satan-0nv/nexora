project('nexora-apps', 'cpp',
  version: '2.0.0',
  license: 'GPL-3.0-or-later',
  meson_version: '>=0.61.0',
  default_options: ['cpp_std=c++20', 'warning_level=3', 'buildtype=debugoptimized'],
)

cpp = meson.get_compiler('cpp')
add_project_arguments(cpp.get_supported_arguments('-Wshadow', '-Wformat=2', '-Wno-unused-parameter', '-Wno-missing-field-initializers'), language: 'cpp')

gio = dependency('gio-2.0', version: '>=2.66')
gio_unix = dependency('gio-unix-2.0')
x11 = dependency('x11')
xrandr = dependency('xrandr')
gtk = dependency('gtk+-3.0', version: '>=3.24', required: get_option('gui'))
vte = dependency('vte-2.91', version: '>=0.68', required: get_option('gui'))
pcre = dependency('libpcre2-8', required: get_option('gui'))
inc = include_directories('.')

core = static_library('nexora-vpn-core',
  files('common/process.cpp', 'common/text.cpp', 'vpn/wireguard.cpp', 'vpn/openvpn.cpp', 'vpn/store.cpp', 'vpn/killswitch.cpp', 'vpn/manager.cpp'),
  include_directories: inc,
  dependencies: [gio, gio_unix],
)

executable('nexora-vpn', files('vpn/main.cpp'), include_directories: inc, link_with: core, dependencies: [gio, gio_unix], install: true)

# Decides what looks like an attack. Without the kernel: the tests need none.
judge = static_library('nexora-shield-judge', files('shield/judge.cpp', 'shield/words.cpp'), include_directories: inc, dependencies: [gio])

checks = static_library('nexora-security-core', files('common/process.cpp', 'common/text.cpp', 'security/checks.cpp', 'security/usb.cpp', 'security/alerts.cpp'),
  include_directories: inc, link_with: judge, dependencies: [gio, gio_unix])
executable('nexora-security', files('security/main.cpp', 'security/watch.cpp'), include_directories: inc, link_with: checks, dependencies: [gio, gio_unix], install: true)

executable('nexora-login', files('login/main.cpp', 'common/text.cpp'), include_directories: inc, dependencies: [gio, gio_unix], install: true)

settings = static_library('nexora-settings-core', files('common/process.cpp', 'common/text.cpp', 'settings/engine.cpp', 'settings/catalog.cpp'),
  include_directories: inc, dependencies: [gio, gio_unix])
executable('nexora-settings', files('settings/main.cpp'), include_directories: inc, link_with: settings, dependencies: [gio, gio_unix], install: true)

night = static_library('nexora-night-core', files('night/light.cpp'), include_directories: inc)
executable('nexora-night', files('night/main.cpp'), include_directories: inc, link_with: night, dependencies: [gio, gio_unix, x11, xrandr], install: true)

# restic cuts, encrypts and stores. "plan" only thinks: its test needs nothing.
backup_plan = static_library('nexora-backup-plan', files('backup/plan.cpp', 'common/json.cpp', 'common/text.cpp'), include_directories: inc)
executable('nexora-backup', files('backup/main.cpp', 'backup/store.cpp', 'common/process.cpp'),
  include_directories: inc, link_with: backup_plan, dependencies: [gio, gio_unix], install: true)

snapshots_plan = static_library('nexora-snapshots-plan', files('snapshots/plan.cpp', 'common/text.cpp'), include_directories: inc)
executable('nexora-snapshots', files('snapshots/main.cpp', 'snapshots/store.cpp', 'common/json.cpp', 'common/process.cpp'),
  include_directories: inc, link_with: snapshots_plan, dependencies: [gio, gio_unix], install: true)

antivirus = static_library('nexora-antivirus-core', files('common/process.cpp', 'common/text.cpp', 'antivirus/engine.cpp', 'antivirus/places.cpp', 'antivirus/guard.cpp'),
  include_directories: inc, dependencies: [gio, gio_unix])
executable('nexora-antivirus', files('antivirus/main.cpp'), include_directories: inc, link_with: antivirus, dependencies: [gio, gio_unix], install: true)

# The shield: a part for the kernel, in C, that clang translates for the checker of
# Linux, and the engine that acts, in C++.
bpf = dependency('libbpf', version: '>=1.5')
executable('nexora-shield', files('shield/main.cpp', 'shield/client.cpp', 'shield/serve.cpp', 'shield/machine.cpp', 'common/process.cpp', 'common/text.cpp'),
  include_directories: inc, link_with: judge, dependencies: [gio, gio_unix, bpf], install: true)
custom_target('shield.bpf',
  input: 'shield/shield.bpf.c', output: 'shield.bpf', depend_files: files('shield/event.h'),
  command: [find_program('clang'), '-target', 'bpf', '-mcpu=v3', '-O2', '-g', '-Wall', '-Werror', '-c', '@INPUT@', '-o', '@OUTPUT@'],
  install: true, install_dir: 'lib' / 'nexora')

if gtk.found() and vte.found()
  executable('nexora-antivirus-center', files('antivirus-center/main.cpp', 'common/async.cpp', 'common/text.cpp'),
    include_directories: inc, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-settings-center', files('settings-center/main.cpp', 'common/async.cpp'),
    include_directories: inc, link_with: settings, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-bluetooth-center', files('bluetooth-center/main.cpp', 'common/async.cpp', 'common/text.cpp'),
    include_directories: inc, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-backup-center', files('backup-center/main.cpp', 'common/async.cpp'),
    include_directories: inc, link_with: backup_plan, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-snapshots-center', files('snapshots-center/main.cpp', 'common/async.cpp'),
    include_directories: inc, link_with: snapshots_plan, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-security-center', files('security-center/main.cpp', 'common/async.cpp'),
    include_directories: inc, link_with: checks, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-vpn-center', files('vpn-center/main.cpp', 'common/async.cpp', 'common/text.cpp'),
    include_directories: inc, dependencies: [gtk, gio_unix], install: true)
  executable('nexora-terminal', files('terminal/main.cpp', 'terminal/settings.cpp', 'terminal/pane.cpp', 'terminal/window.cpp'),
    include_directories: inc, dependencies: [gtk, vte, pcre, gio_unix], install: true)
endif

data = get_option('datadir')
install_data('data/org.nexora.settings.desktop', 'data/org.nexora.security.desktop', 'data/org.nexora.antivirus.desktop', 'data/org.nexora.backup.desktop', 'data/org.nexora.snapshots.desktop', 'data/org.nexora.vpn.desktop', 'data/org.nexora.terminal.desktop', install_dir: data / 'applications')
install_data('data/org.nexora.security.policy', 'data/org.nexora.antivirus.policy', 'data/org.nexora.shield.policy', 'data/org.nexora.vpn.policy', 'data/org.nexora.login.policy', 'data/org.nexora.snapshots.policy', install_dir: data / 'polkit-1' / 'actions')
install_data('data/nexora-terminal-helper.desktop', install_dir: data / 'xfce4' / 'helpers', rename: 'nexora-terminal.desktop')
install_data('data/org.nexora.settings.svg', 'data/org.nexora.security.svg', 'data/org.nexora.antivirus.svg', 'data/org.nexora.backup.svg', 'data/org.nexora.snapshots.svg', 'data/org.nexora.vpn.svg', 'data/org.nexora.terminal.svg', install_dir: data / 'icons' / 'hicolor' / 'scalable' / 'apps')
install_data('data/nexora-vpn-lock.service', 'data/nexora-shield.service', install_dir: 'lib' / 'systemd' / 'system')
install_data('data/nexora-snapshots.service', install_dir: 'lib' / 'systemd' / 'system')
# Always there, and it only starts after a trial: see its conditions.
install_symlink('nexora-snapshots.service', pointing_to: '../nexora-snapshots.service', install_dir: 'lib' / 'systemd' / 'system' / 'multi-user.target.wants')
install_data('data/00-nexora-snapshots.hook', install_dir: data / 'libalpm' / 'hooks')
install_data('data/nexora-backup.service', 'data/nexora-backup.timer', install_dir: 'lib' / 'systemd' / 'user')
install_data('data/org.nexora.antivirus.menu.desktop', install_dir: data / 'kio' / 'servicemenus', rename: 'org.nexora.antivirus.desktop')
install_data('data/90-nexora-usb.rules', install_dir: 'lib' / 'udev' / 'rules.d')
install_data('data/org.nexora.security.alerts.desktop', 'data/org.nexora.antivirus.guard.desktop', 'data/org.nexora.night.desktop', install_dir: '/etc/xdg/autostart')
install_data('data/org.nexora.backup.remind.desktop', 'data/org.nexora.snapshots.trial.desktop', install_dir: '/etc/xdg/autostart')
install_data('data/90-nexora-vpn', install_dir: 'lib' / 'NetworkManager' / 'dispatcher.d', install_mode: 'rwxr-xr-x')

test('vpn', executable('test-vpn', files('tests/test_vpn.cpp'), include_directories: inc, link_with: core, dependencies: [gio, gio_unix]))
test('security', executable('test-security', files('tests/test_security.cpp'), include_directories: inc, link_with: checks, dependencies: [gio, gio_unix]))
test('json', executable('test-json', files('tests/test_json.cpp'), include_directories: inc, link_with: backup_plan))
test('backup', executable('test-backup', files('tests/test_backup.cpp'), include_directories: inc, link_with: backup_plan))
test('snapshots', executable('test-snapshots', files('tests/test_snapshots.cpp'), include_directories: inc, link_with: snapshots_plan))
test('night', executable('test-night', files('tests/test_night.cpp'), include_directories: inc, link_with: night))
test('settings', executable('test-settings', files('tests/test_settings.cpp'), include_directories: inc, link_with: settings, dependencies: [gio, gio_unix]))
test('shield', executable('test-shield', files('tests/test_shield.cpp'), include_directories: inc, link_with: judge))
test('antivirus', executable('test-antivirus', files('tests/test_antivirus.cpp'), include_directories: inc, link_with: antivirus, dependencies: [gio, gio_unix]))
