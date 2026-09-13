#ifndef BPMA_ANALYSIS_TEMPO_REFINE_H
#define BPMA_ANALYSIS_TEMPO_REFINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct bpma_tempo_refine_config {
	const float *envelope;
	const float *scores;
	size_t envelope_count;
	size_t first_lag;
	size_t score_count;
	size_t hop_size;
	uint32_t sample_rate;
	double minimum_bpm;
	double maximum_bpm;
};

bool bpma_tempo_refine_lag(const struct bpma_tempo_refine_config *config,
	size_t score_index, double *out_lag);

#endif
