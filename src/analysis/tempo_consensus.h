#ifndef BPMA_ANALYSIS_TEMPO_CONSENSUS_H
#define BPMA_ANALYSIS_TEMPO_CONSENSUS_H

#include "analysis/tempo.h"

#include <stdbool.h>
#include <stddef.h>

enum {
	BPMA_TEMPO_REGION_DURATION_SECONDS = 12,
	BPMA_TEMPO_REGION_OVERLAP_PERCENT = 50,
};

struct bpma_tempo_consensus_result {
	double bpm;
	float agreement;
	float peak_prominence;
	float candidate_separation;
	float harmonic_strength;
	size_t region_count;
	size_t usable_region_count;
	size_t contributing_region_count;
	size_t agreeing_region_count;
	bool valid;
	bool used_global_fallback;
	bool conflicting;
};

struct bpma_tempo_consensus;

enum bpma_tempo_status bpma_tempo_consensus_create(
	const struct bpma_tempo_config *config,
	struct bpma_tempo_consensus **out_consensus);

enum bpma_tempo_status bpma_tempo_consensus_analyze(
	struct bpma_tempo_consensus *consensus,
	const float *conditioned_envelope, size_t envelope_count,
	struct bpma_tempo_consensus_result *out_result);

void bpma_tempo_consensus_destroy(struct bpma_tempo_consensus *consensus);

#endif
