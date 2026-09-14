#ifndef BPMA_ANALYSIS_ONSET_FUSION_H
#define BPMA_ANALYSIS_ONSET_FUSION_H

#include "analysis/condition.h"
#include "analysis/onset.h"

#include <stddef.h>

enum bpma_onset_fusion_status {
	BPMA_ONSET_FUSION_OK = 0,
	BPMA_ONSET_FUSION_INVALID_ARGUMENT,
	BPMA_ONSET_FUSION_INVALID_DATA,
};

// output and scratch must each hold the onset envelope count
enum bpma_onset_fusion_status bpma_onset_fuse_bands(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, float *output, float *scratch,
	size_t count, size_t *out_active_band_count);

#endif
