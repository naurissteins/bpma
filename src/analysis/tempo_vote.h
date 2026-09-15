#ifndef BPMA_ANALYSIS_TEMPO_VOTE_H
#define BPMA_ANALYSIS_TEMPO_VOTE_H

#include "analysis/tempo_consensus.h"

struct bpma_tempo_vote;

enum bpma_tempo_status bpma_tempo_vote_create(
	const struct bpma_tempo_config *config,
	struct bpma_tempo_vote **out_vote);

enum bpma_tempo_status bpma_tempo_vote_analyze(struct bpma_tempo_vote *vote,
	const float *conditioned_envelope, size_t envelope_count,
	struct bpma_tempo_consensus_result *out_result);

void bpma_tempo_vote_destroy(struct bpma_tempo_vote *vote);

#endif
