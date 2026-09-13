#ifndef BPMA_ANALYSIS_TEMPO_REGION_H
#define BPMA_ANALYSIS_TEMPO_REGION_H

#include "analysis/tempo.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct bpma_tempo_region_layout {
	uint32_t sample_rate;
	size_t hop_size;
	size_t size;
	size_t stride;
};

struct bpma_tempo_region_quality {
	double duration_seconds;
	double activity_span_seconds;
	size_t active_onset_count;
	bool usable;
};

bool bpma_tempo_region_calculate_layout(const struct bpma_tempo_config *config,
	struct bpma_tempo_region_layout *out_layout);
struct bpma_tempo_region_quality bpma_tempo_region_measure(
	const struct bpma_tempo_region_layout *layout, const float *envelope);
bool bpma_tempo_region_weight(const struct bpma_tempo_region_quality *quality,
	const struct bpma_tempo_candidate *candidate, double *out_weight);

#endif
