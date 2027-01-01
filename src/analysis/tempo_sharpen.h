#ifndef BPMA_ANALYSIS_TEMPO_SHARPEN_H
#define BPMA_ANALYSIS_TEMPO_SHARPEN_H

#include "analysis/condition.h"
#include "analysis/result.h"

#include <stddef.h>

// Measures an accepted BPM across many beats to reduce lag rounding error
// The result stays unchanged when longer spans do not support a close tempo
void bpma_tempo_sharpen(const struct bpma_condition_config *config,
	const float *envelope, size_t count, struct bpm_result *result);

#endif
