#ifndef BPMA_ANALYSIS_TEMPO_OCTAVE_H
#define BPMA_ANALYSIS_TEMPO_OCTAVE_H

#include "analysis/condition.h"
#include "analysis/onset.h"
#include "analysis/result.h"

enum bpma_tempo_octave_status {
	BPMA_TEMPO_OCTAVE_OK = 0,
	BPMA_TEMPO_OCTAVE_OUT_OF_MEMORY,
	BPMA_TEMPO_OCTAVE_INVALID_DATA,
};

// Chooses between an accepted BPM and its half-time and double-time readings
// A rejected result stays rejected and validity never changes
enum bpma_tempo_octave_status bpma_tempo_octave_select(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, struct bpm_result *result);

#endif
