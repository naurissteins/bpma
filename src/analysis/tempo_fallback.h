#ifndef BPMA_ANALYSIS_TEMPO_FALLBACK_H
#define BPMA_ANALYSIS_TEMPO_FALLBACK_H

#include "analysis/condition.h"
#include "analysis/onset.h"
#include "analysis/result.h"
#include "analysis/tempo_consensus.h"

#include <stddef.h>

enum bpma_tempo_fallback_status {
	BPMA_TEMPO_FALLBACK_OK = 0,
	BPMA_TEMPO_FALLBACK_INVALID_ARGUMENT,
	BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY,
	BPMA_TEMPO_FALLBACK_INVALID_DATA,
};

enum bpma_tempo_fallback_status bpma_tempo_fallback_analyze(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, float *conditioned_envelope,
	size_t envelope_count, const struct bpma_signal_quality *signal_quality,
	struct bpma_tempo_consensus *consensus,
	struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result);

#endif
