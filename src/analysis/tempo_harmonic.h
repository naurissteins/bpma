#ifndef BPMA_ANALYSIS_TEMPO_HARMONIC_H
#define BPMA_ANALYSIS_TEMPO_HARMONIC_H

#include "analysis/tempo.h"

#include <stdbool.h>
#include <stddef.h>

bool bpma_tempo_rank_harmonics(const float *scores, size_t first_lag,
	size_t score_count, struct bpma_tempo_candidate *candidates,
	size_t candidate_count, bool prefer_prior, size_t *out_selected_index);

#endif
