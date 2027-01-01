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
sndfile_dependency = dependency('sndfile', version: '>=1.2.0')
kissfft_dependency = dependency(
  'kissfft-float',
  version: '>=131.1.0',
  method: 'pkg-config',
)
math_dependency = cc.find_library('m')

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

project_includes = include_directories('.', 'src')

bpma_core = static_library(
  'bpma-core',
  'src/analysis/analyzer.c',
  'src/analysis/condition.c',
  'src/analysis/fft.c',
  'src/analysis/onset.c',
  'src/analysis/onset_fusion.c',
  'src/analysis/result.c',
  'src/analysis/spectrum.c',
  'src/analysis/tempo.c',
  'src/analysis/tempo_band_vote.c',
  'src/analysis/tempo_comb.c',
  'src/analysis/tempo_consensus.c',
  'src/analysis/tempo_correlation.c',
  'src/analysis/tempo_evidence.c',
  'src/analysis/tempo_fallback.c',
  'src/analysis/tempo_fourier.c',
  'src/analysis/tempo_grid.c',
  'src/analysis/tempo_harmonic.c',
  'src/analysis/tempo_interval.c',
  'src/analysis/tempo_octave.c',
  'src/analysis/tempo_refine.c',
  'src/analysis/tempo_region.c',
  'src/analysis/tempo_sharpen.c',
  'src/analysis/tempo_tempogram.c',
  'src/analysis/tempo_vote.c',
  'src/analysis/tempo_vote_pair.c',
  'src/audio/downmix.c',
  'src/audio/file.c',
  dependencies: [sndfile_dependency, kissfft_dependency, math_dependency],
  include_directories: project_includes,
)

bpma_core_dependency = declare_dependency(
  dependencies: [sndfile_dependency, kissfft_dependency, math_dependency],
  include_directories: project_includes,
  link_with: bpma_core,
)

bpma = executable(
  'bpma',
  'src/main.c',
  dependencies: bpma_core_dependency,
  install: true,
)

fs = import('fs')

if fs.exists('tests/meson.build')
  subdir('tests')
endif
