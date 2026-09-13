#ifndef BPMA_ANALYSIS_ANALYZER_H
#define BPMA_ANALYSIS_ANALYZER_H

#include "analysis/result.h"

#include <stddef.h>
#include <stdint.h>

enum {
	BPMA_ANALYZER_MIN_SAMPLE_RATE = 8000,
	BPMA_ANALYZER_MAX_SAMPLE_RATE = 192000,
	BPMA_ANALYZER_MAX_DURATION_SECONDS = 6 * 60 * 60,
};

enum bpma_analyzer_status {
	BPMA_ANALYZER_OK = 0,
	BPMA_ANALYZER_INVALID_ARGUMENT,
	BPMA_ANALYZER_UNSUPPORTED_SAMPLE_RATE,
	BPMA_ANALYZER_OUT_OF_MEMORY,
	BPMA_ANALYZER_INVALID_STATE,
	BPMA_ANALYZER_FRAME_LIMIT,
	BPMA_ANALYZER_ENVELOPE_LIMIT,
	BPMA_ANALYZER_ANALYSIS_FAILED,
};

// observed magnitudes are borrowed until the callback returns
// observers must not call analyzer functions
typedef void (*bpma_analyzer_spectrum_observer)(const float *magnitudes,
	size_t first_bin, size_t magnitude_count, void *context);

struct bpma_analyzer;

enum bpma_analyzer_status bpma_analyzer_create(uint32_t sample_rate,
	bpma_analyzer_spectrum_observer observer, void *observer_context,
	struct bpma_analyzer **out_analyzer);

enum bpma_analyzer_status bpma_analyzer_push(struct bpma_analyzer *analyzer,
	const float *samples, size_t sample_count);

enum bpma_analyzer_status bpma_analyzer_finish(struct bpma_analyzer *analyzer);

uint32_t bpma_analyzer_sample_rate(const struct bpma_analyzer *analyzer);
size_t bpma_analyzer_frame_size(const struct bpma_analyzer *analyzer);
size_t bpma_analyzer_hop_size(const struct bpma_analyzer *analyzer);
uint64_t bpma_analyzer_frame_count(const struct bpma_analyzer *analyzer);

// returned storage is borrowed until the next push or destruction
const float *bpma_analyzer_raw_flux_envelope(
	const struct bpma_analyzer *analyzer, size_t *out_count);
const float *bpma_analyzer_conditioned_onset_envelope(
	const struct bpma_analyzer *analyzer, size_t *out_count);
bool bpma_analyzer_signal_quality(const struct bpma_analyzer *analyzer,
	struct bpma_signal_quality *out_quality);
bool bpma_analyzer_tempo_consensus(const struct bpma_analyzer *analyzer,
	struct bpma_tempo_consensus_result *out_result);
bool bpma_analyzer_result(
	const struct bpma_analyzer *analyzer, struct bpm_result *out_result);
size_t bpma_analyzer_maximum_envelope_count(
	const struct bpma_analyzer *analyzer);

void bpma_analyzer_destroy(struct bpma_analyzer *analyzer);

#endif
