#ifndef BPMA_ANALYSIS_TEMPO_COMB_H
#define BPMA_ANALYSIS_TEMPO_COMB_H

#include <stdbool.h>
#include <stddef.h>

// Measures the normalized energy retained by a decaying comb resonator
bool bpma_tempo_comb_score(
	const float *envelope, size_t count, double lag, float *out_score);

#endif
