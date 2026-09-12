#ifndef BPMA_ANALYSIS_CONDITION_H
#define BPMA_ANALYSIS_CONDITION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum bpma_condition_status {
	BPMA_CONDITION_OK = 0,
	BPMA_CONDITION_INVALID_ARGUMENT,
	BPMA_CONDITION_UNSUPPORTED_CONFIGURATION,
	BPMA_CONDITION_NONFINITE_DATA,
};

struct bpma_condition_config {
	uint32_t sample_rate;
	size_t hop_size;
};

struct bpma_signal_quality {
	double analyzed_duration_seconds;
	double activity_span_seconds;
	double normalization_rms;
	size_t active_onset_count;
	bool usable;
};

// raw and conditioned storage must not overlap
enum bpma_condition_status bpma_condition_envelope(
	const struct bpma_condition_config *config, const float *raw,
	size_t count, float *conditioned,
	struct bpma_signal_quality *out_quality);

#endif
