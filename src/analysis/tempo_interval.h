#ifndef BPMA_ANALYSIS_TEMPO_INTERVAL_H
#define BPMA_ANALYSIS_TEMPO_INTERVAL_H

#include <stdbool.h>
#include <stddef.h>

// Measures repeated salient-onset intervals at a candidate period
bool bpma_tempo_interval_score(
	const float *envelope, size_t count, double lag, float *out_score);

#endif
