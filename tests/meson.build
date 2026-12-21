bash = find_program('bash')

# Fixtures are staged in the build directory so PCI slot names can contain ':'.
staged_fixtures = custom_target(
  'fixtures',
  output: 'staged-fixtures',
  command: [
    bash,
    meson.current_source_dir() / 'stage-fixtures.sh',
    meson.current_source_dir() / 'fixtures',
    '@OUTPUT@',
  ],
  build_always_stale: true,
  build_by_default: true,
)
fixtures = meson.current_build_dir() / 'staged-fixtures'

unit_tests = [
  'test_common',
  'test_hardware',
  'test_system',
  'test_power',
  'test_hostile',
]

foreach name : unit_tests
  exe = executable(
    name,
    'unit' / name + '.c',
    include_directories: [inc, include_directories('unit')],
    dependencies: [nexora_dep],
  )
  test(name, exe, args: [fixtures], depends: [staged_fixtures], suite: 'unit')
endforeach

test(
  'cli_fixtures',
  bash,
  args: [
    files('integration/cli_fixtures.sh'),
    nexora_cli.full_path(),
    fixtures,
  ],
  depends: [nexora_cli, staged_fixtures],
  suite: 'integration',
)
