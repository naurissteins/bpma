#ifndef BPMA_ANALYSIS_TEMPO_EVIDENCE_H
#define BPMA_ANALYSIS_TEMPO_EVIDENCE_H

#include "analysis/tempo.h"

#include <stdbool.h>

struct bpma_tempo_selection_evidence {
	float peak_prominence;
	float candidate_separation;
	float harmonic_strength;
};

bool bpma_tempo_measure_selection_evidence(const struct bpma_tempo *tempo,
	struct bpma_tempo_selection_evidence *out_evidence);

#endif
