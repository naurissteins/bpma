#ifndef BPMA_ANALYSIS_RESULT_H
#define BPMA_ANALYSIS_RESULT_H

#include "analysis/condition.h"
#include "analysis/tempo_consensus.h"

#include <stdbool.h>

struct bpm_result {
	double bpm;
	float confidence; // Bounded evidence score, not a probability
	bool valid;
};

enum bpma_result_status {
	BPMA_RESULT_OK = 0,
	BPMA_RESULT_INVALID_ARGUMENT,
	BPMA_RESULT_INVALID_DATA,
};

enum bpma_result_status bpma_result_evaluate(
	const struct bpma_signal_quality *signal_quality,
	const struct bpma_tempo_consensus_result *tempo_consensus,
	struct bpm_result *out_result);

// Moves a valid BPM by whole octaves into the inclusive range, rounded to 0.1
// Returns false without changing the result when no octave fits
bool bpma_result_fit_range(
	struct bpm_result *result, double minimum_bpm, double maximum_bpm);

#endif
