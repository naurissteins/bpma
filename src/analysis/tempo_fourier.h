#ifndef BPMA_ANALYSIS_TEMPO_FOURIER_H
#define BPMA_ANALYSIS_TEMPO_FOURIER_H

#include <stdbool.h>
#include <stddef.h>

// Measures phase coherence at one pulse period and performs no allocation
bool bpma_tempo_fourier_score(
	const float *envelope, size_t count, double lag, float *out_score);

#endif
