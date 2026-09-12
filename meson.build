project(
  'bpma',
  'c',
  version: '0.1.0',
  meson_version: '>=1.0.0',
  default_options: [
    'buildtype=debugoptimized',
    'c_std=c11',
    'warning_level=3',
  ],
)

cc = meson.get_compiler('c')

warning_arguments = [
  '-Wconversion',
  '-Wmissing-prototypes',
  '-Wshadow',
  '-Wsign-conversion',
  '-Wstrict-prototypes',
  '-Wundef',
]

foreach argument : warning_arguments
  if cc.has_argument(argument)
    add_project_arguments(argument, language: 'c')
  endif
endforeach

version_configuration = configuration_data()
version_configuration.set_quoted('BPMA_VERSION', meson.project_version())
configure_file(
  output: 'config.h',
  configuration: version_configuration,
)

bpma = executable(
  'bpma',
  'src/main.c',
  include_directories: include_directories('.'),
  install: true,
)

test('cli-help', bpma, args: ['--help'], suite: 'cli')
test('cli-version', bpma, args: ['--version'], suite: 'cli')
