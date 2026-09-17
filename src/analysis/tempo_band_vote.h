#ifndef BPMA_ANALYSIS_TEMPO_BAND_VOTE_H
#define BPMA_ANALYSIS_TEMPO_BAND_VOTE_H

#include "analysis/condition.h"
#include "analysis/onset.h"
#include "analysis/tempo_consensus.h"

#include <stdbool.h>
#include <stddef.h>

enum bpma_tempo_band_vote_status {
	BPMA_TEMPO_BAND_VOTE_OK = 0,
	BPMA_TEMPO_BAND_VOTE_INVALID_ARGUMENT,
	BPMA_TEMPO_BAND_VOTE_OUT_OF_MEMORY,
	BPMA_TEMPO_BAND_VOTE_INVALID_DATA,
};

struct bpma_tempo_band_evidence {
	double bpm;
	float agreement;
	float harmonic_strength;
	bool valid;
};

struct bpma_tempo_band_vote_result {
	double bpm;
	float confidence;
	size_t eligible_band_count;
	size_t supporting_band_count;
	bool valid;
};

bool bpma_tempo_band_vote_select(
	const struct bpma_tempo_band_evidence *evidence, size_t count,
	double global_bpm, struct bpma_tempo_band_vote_result *out_result);

enum bpma_tempo_band_vote_status bpma_tempo_band_vote_analyze(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, const float *conditioned_envelope,
	size_t envelope_count,
	const struct bpma_tempo_consensus_result *reference,
	struct bpma_tempo_band_vote_result *out_result);

#endif
