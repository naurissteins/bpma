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

enum bpma_tempo_periodicity_method {
	BPMA_TEMPO_AUTOCORRELATION = 0,
	BPMA_TEMPO_FOURIER,
	BPMA_TEMPO_ONSET_INTERVAL,
	BPMA_TEMPO_BEAT_GRID,
	BPMA_TEMPO_COMB_FILTER,
	BPMA_TEMPO_FOURIER_TEMPOGRAM,
	BPMA_TEMPO_CORRELATION_TEMPOGRAM,
	BPMA_TEMPO_PERIODICITY_METHOD_COUNT,
};

struct bpma_tempo_config {
	uint32_t sample_rate;
	size_t hop_size;
	double minimum_bpm;
	double maximum_bpm;
	enum bpma_tempo_periodicity_method periodicity_method;
};

struct bpma_tempo_grid {
	// The exact envelope rate in hops per second is numerator / denominator
	uint32_t envelope_rate_numerator;
	size_t envelope_rate_denominator;
	size_t minimum_lag;
	size_t maximum_lag;
};

enum bpma_tempo_relation {
	BPMA_TEMPO_UNRELATED = 0,
	BPMA_TEMPO_HALF_TIME,
	BPMA_TEMPO_SAME_TIME,
	BPMA_TEMPO_DOUBLE_TIME,
};

struct bpma_tempo_candidate {
	float refined_score;  // Periodicity evidence at the refined lag
	float score;	      // Unmodified local periodicity evidence
	float prominence;     // Peak height above the stronger adjacent lag
	float harmonic_score; // Weighted fundamental and related-lag evidence
	size_t lag;
	double refined_lag;
	double bpm;
	enum bpma_tempo_relation relation_to_selected; // Relative to the winner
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

// The selected candidate is borrowed until the next score call
const struct bpma_tempo_candidate *bpma_tempo_selected_candidate(
	const struct bpma_tempo *tempo);

// Classifies candidate_bpm relative to reference_bpm within the harmonic
// relation tolerance
enum bpma_tempo_relation bpma_tempo_classify_relation(
	double reference_bpm, double candidate_bpm);

void bpma_tempo_destroy(struct bpma_tempo *tempo);

#endif
