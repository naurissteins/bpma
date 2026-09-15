#ifndef BPMA_ANALYSIS_TEMPO_REFINE_H
#define BPMA_ANALYSIS_TEMPO_REFINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef bool (*bpma_tempo_periodicity_score)(
	const float *envelope, size_t count, double lag, float *out_score);
typedef bool (*bpma_tempo_prepared_score)(
	const void *context, double lag, float *out_score);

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
	bpma_tempo_periodicity_score score;
	bpma_tempo_prepared_score prepared_score;
	const void *score_context;
};

bool bpma_tempo_refine_lag(const struct bpma_tempo_refine_config *config,
	size_t score_index, double *out_lag);

#endif
