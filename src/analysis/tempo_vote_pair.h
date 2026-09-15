#ifndef BPMA_ANALYSIS_TEMPO_VOTE_PAIR_H
#define BPMA_ANALYSIS_TEMPO_VOTE_PAIR_H

#include "analysis/condition.h"
#include "analysis/result.h"
#include "analysis/tempo_consensus.h"

#include <stdbool.h>
#include <stddef.h>

bool bpma_tempo_vote_pair_corroborate(struct bpm_result *result,
	const struct bpma_tempo_consensus_result *autocorrelation,
	const struct bpm_result *autocorrelation_result,
	const struct bpma_tempo_consensus_result *joint,
	const struct bpm_result *joint_result,
	const struct bpma_tempo_consensus_result *reference);

enum bpma_tempo_status bpma_tempo_vote_pair_analyze(
	const struct bpma_tempo_config *config,
	const struct bpma_signal_quality *signal_quality, const float *envelope,
	size_t count, const struct bpma_tempo_consensus_result *reference,
	struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result, bool *out_accepted);

#endif
