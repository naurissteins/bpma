#ifndef BPMA_ANALYSIS_TEMPO_H
#define BPMA_ANALYSIS_TEMPO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	BPMA_TEMPO_DEFAULT_MINIMUM_BPM = 60,
	BPMA_TEMPO_DEFAULT_MAXIMUM_BPM = 240,
	BPMA_TEMPO_MAX_CANDIDATES = 8,
};

enum bpma_tempo_status {
	BPMA_TEMPO_OK = 0,
	BPMA_TEMPO_INVALID_ARGUMENT,
	BPMA_TEMPO_UNSUPPORTED_CONFIGURATION,
	BPMA_TEMPO_OUT_OF_MEMORY,
	BPMA_TEMPO_INSUFFICIENT_DATA,
	BPMA_TEMPO_INVALID_DATA,
};

struct bpma_tempo_config {
	uint32_t sample_rate;
	size_t hop_size;
	double minimum_bpm;
	double maximum_bpm;
};

struct bpma_tempo_grid {
	// The exact envelope rate in hops per second is numerator / denominator
	uint32_t envelope_rate_numerator;
	size_t envelope_rate_denominator;
	size_t minimum_lag;
	size_t maximum_lag;
};

struct bpma_tempo_candidate {
	float score;
	size_t lag;
	double refined_lag;
	double bpm;
};

struct bpma_tempo;

enum bpma_tempo_status bpma_tempo_create(
	const struct bpma_tempo_config *config, struct bpma_tempo **out_tempo);

bool bpma_tempo_grid(
	const struct bpma_tempo *tempo, struct bpma_tempo_grid *out_grid);

enum bpma_tempo_status bpma_tempo_bpm_to_lag(
	const struct bpma_tempo *tempo, double bpm, double *out_lag);
enum bpma_tempo_status bpma_tempo_lag_to_bpm(
	const struct bpma_tempo *tempo, double lag, double *out_bpm);

// Scoring performs no allocation and requires two overlapping values at every
// lag
enum bpma_tempo_status bpma_tempo_score(struct bpma_tempo *tempo,
	const float *conditioned_envelope, size_t envelope_count);

// Scores are contiguous from out_first_lag and borrowed until the next score
// call
const float *bpma_tempo_periodicity(const struct bpma_tempo *tempo,
	size_t *out_first_lag, size_t *out_count);

// Candidates are ranked by score, then ascending discrete lag, and borrowed
// until the next score call
const struct bpma_tempo_candidate *bpma_tempo_candidates(
	const struct bpma_tempo *tempo, size_t *out_count);

void bpma_tempo_destroy(struct bpma_tempo *tempo);

#endif
