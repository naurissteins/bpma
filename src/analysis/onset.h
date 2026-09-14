#ifndef BPMA_ANALYSIS_ONSET_H
#define BPMA_ANALYSIS_ONSET_H

#include <stddef.h>
#include <stdint.h>

enum {
	BPMA_ONSET_BAND_COUNT = 6,
};

enum bpma_onset_status {
	BPMA_ONSET_OK = 0,
	BPMA_ONSET_INVALID_ARGUMENT,
	BPMA_ONSET_UNSUPPORTED_CONFIGURATION,
	BPMA_ONSET_OUT_OF_MEMORY,
	BPMA_ONSET_ENVELOPE_LIMIT,
	BPMA_ONSET_CAPACITY_NOT_RESERVED,
	BPMA_ONSET_NONFINITE_DATA,
};

struct bpma_onset;

struct bpma_onset_config {
	size_t magnitude_count;
	size_t maximum_envelope_count;
	uint32_t sample_rate;
	size_t frame_size;
	size_t first_bin;
};

enum bpma_onset_status bpma_onset_create(
	const struct bpma_onset_config *config, struct bpma_onset **out_onset);

enum bpma_onset_status bpma_onset_reserve(
	struct bpma_onset *onset, size_t additional_count);

// appends the mean positive difference; the first value is zero
// processing allocates nothing and requires one reserved slot
enum bpma_onset_status bpma_onset_process(struct bpma_onset *onset,
	const float *magnitudes, size_t magnitude_count, float *out_flux);

// returned storage is borrowed until reserve or destruction
const float *bpma_onset_envelope(
	const struct bpma_onset *onset, size_t *out_count);
const float *bpma_onset_band_envelope(
	const struct bpma_onset *onset, size_t band_index, size_t *out_count);
size_t bpma_onset_maximum_envelope_count(const struct bpma_onset *onset);

void bpma_onset_destroy(struct bpma_onset *onset);

#endif
