project(
  'nexora',
  'c',
  version: '0.2.0-dev',
  license: 'GPL-3.0-or-later',
  meson_version: '>=1.0.0',
  default_options: [
    'c_std=c17',
    'warning_level=3',
    'buildtype=debugoptimized',
  ],
)

cc = meson.get_compiler('c')

add_project_arguments(
  cc.get_supported_arguments(
    '-Wshadow',
    '-Wstrict-prototypes',
    '-Wmissing-prototypes',
    '-Wformat=2',
    '-Wvla',
    '-Wno-unused-parameter',
  ),
  language: 'c',
)

add_project_arguments(
  '-DNX_VERSION="@0@"'.format(meson.project_version()),
  '-DNX_PCI_IDS_PATH="@0@"'.format(get_option('pci_ids_path')),
  '-D_POSIX_C_SOURCE=200809L',
  '-D_DEFAULT_SOURCE',
  language: 'c',
)

sdbus = dependency('libsystemd', required: get_option('power_backend'))
if sdbus.found()
  add_project_arguments('-DNX_HAVE_SDBUS=1', language: 'c')
endif

inc = include_directories('include')

core_sources = files(
  'src/core/common/errors.c',
  'src/core/common/logger.c',
  'src/core/common/sysfs.c',
  'src/core/hardware/battery.c',
  'src/core/hardware/cpu.c',
  'src/core/hardware/detection.c',
  'src/core/hardware/gpu.c',
  'src/core/hardware/memory.c',
  'src/core/hardware/pci.c',
  'src/core/power/power_manager.c',
  'src/core/power/profiles.c',
  'src/core/system/system_info.c',
)

libnexora = static_library(
  'nexora-core',
  core_sources,
  include_directories: inc,
  dependencies: [sdbus],
)

nexora_dep = declare_dependency(
  link_with: libnexora,
  include_directories: inc,
  dependencies: [sdbus],
)

nexora_cli = executable(
  'nexora',
  files('src/cli/main.c', 'src/cli/hardware.c', 'src/cli/performance.c'),
  include_directories: inc,
  dependencies: [nexora_dep],
  install: true,
)

subdir('tests')
