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
  'src/analysis/tempo_consensus.c',
  'src/analysis/tempo_correlation.c',
  'src/analysis/tempo_evidence.c',
  'src/analysis/tempo_fallback.c',
  'src/analysis/tempo_fourier.c',
  'src/analysis/tempo_grid.c',
  'src/analysis/tempo_harmonic.c',
  'src/analysis/tempo_interval.c',
  'src/analysis/tempo_refine.c',
  'src/analysis/tempo_region.c',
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

test('cli-help', bpma, args: ['--help'], suite: 'cli')
test('cli-version', bpma, args: ['--version'], suite: 'cli')

cli_result_test = executable(
  'cli-result-test',
  'tests/cli_result_test.c',
  c_args: ['-D_XOPEN_SOURCE=700'],
  dependencies: [sndfile_dependency, math_dependency],
)

test(
  'cli-result',
  cli_result_test,
  args: [bpma],
  suite: 'cli',
  timeout: 60,
)

audio_file_test = executable(
  'audio-file-test',
  'tests/audio_file_test.c',
  c_args: ['-D_POSIX_C_SOURCE=200809L'],
  dependencies: bpma_core_dependency,
)

test('audio-file', audio_file_test, suite: 'audio')

audio_downmix_test = executable(
  'audio-downmix-test',
  'tests/audio_downmix_test.c',
  dependencies: bpma_core_dependency,
)

test('audio-downmix', audio_downmix_test, suite: 'audio')

analyzer_test = executable(
  'analyzer-test',
  'tests/analyzer_test.c',
  dependencies: bpma_core_dependency,
)

test('analyzer', analyzer_test, suite: 'analysis')

analyzer_flux_test = executable(
  'analyzer-flux-test',
  'tests/analyzer_flux_test.c',
  dependencies: bpma_core_dependency,
)

test('analyzer-flux', analyzer_flux_test, suite: 'analysis')

analyzer_result_test = executable(
  'analyzer-result-test',
  'tests/analyzer_result_test.c',
  dependencies: bpma_core_dependency,
)

test('analyzer-result', analyzer_result_test, suite: 'analysis')

analyzer_matrix_test = executable(
  'analyzer-matrix-test',
  'tests/analyzer_matrix_test.c',
  dependencies: bpma_core_dependency,
)

test(
  'analyzer-matrix',
  analyzer_matrix_test,
  suite: 'analysis',
  timeout: 300,
)

condition_test = executable(
  'condition-test',
  'tests/condition_test.c',
  dependencies: bpma_core_dependency,
)

test('condition', condition_test, suite: 'analysis')

tempo_test = executable(
  'tempo-test',
  'tests/tempo_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo', tempo_test, suite: 'analysis')

tempo_fourier_test = executable(
  'tempo-fourier-test',
  'tests/tempo_fourier_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-fourier', tempo_fourier_test, suite: 'analysis')

tempo_grid_test = executable(
  'tempo-grid-test',
  'tests/tempo_grid_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-grid', tempo_grid_test, suite: 'analysis')

tempo_interval_test = executable(
  'tempo-interval-test',
  'tests/tempo_interval_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-interval', tempo_interval_test, suite: 'analysis')

tempo_fallback_test = executable(
  'tempo-fallback-test',
  'tests/tempo_fallback_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-fallback', tempo_fallback_test, suite: 'analysis')

tempo_candidate_test = executable(
  'tempo-candidate-test',
  'tests/tempo_candidate_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-candidate', tempo_candidate_test, suite: 'analysis')

tempo_harmonic_test = executable(
  'tempo-harmonic-test',
  'tests/tempo_harmonic_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-harmonic', tempo_harmonic_test, suite: 'analysis')

tempo_consensus_test = executable(
  'tempo-consensus-test',
  'tests/tempo_consensus_test.c',
  dependencies: bpma_core_dependency,
)

test('tempo-consensus', tempo_consensus_test, suite: 'analysis')

result_test = executable(
  'result-test',
  'tests/result_test.c',
  dependencies: bpma_core_dependency,
)

test('result', result_test, suite: 'analysis')

fft_test = executable(
  'fft-test',
  'tests/fft_test.c',
  dependencies: bpma_core_dependency,
)

test('fft', fft_test, suite: 'analysis')

onset_test = executable(
  'onset-test',
  'tests/onset_test.c',
  dependencies: bpma_core_dependency,
)

test('onset', onset_test, suite: 'analysis')

spectrum_test = executable(
  'spectrum-test',
  'tests/spectrum_test.c',
  dependencies: bpma_core_dependency,
)

test('spectrum', spectrum_test, suite: 'analysis')

spectrum_window_test = executable(
  'spectrum-window-test',
  'tests/spectrum_window_test.c',
  dependencies: bpma_core_dependency,
)

test('spectrum-window', spectrum_window_test, suite: 'analysis')
