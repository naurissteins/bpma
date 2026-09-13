#ifndef BPMA_ANALYSIS_TEMPO_CORRELATION_H
#define BPMA_ANALYSIS_TEMPO_CORRELATION_H

#include <stdbool.h>
#include <stddef.h>

bool bpma_tempo_correlation(
	const float *envelope, size_t count, double lag, float *out_score);

#endif
