#include "analysis/tempo_evidence.h"

#include <math.h>
#include <stddef.h>

bool bpma_tempo_measure_selection_evidence(const struct bpma_tempo *tempo,
	struct bpma_tempo_selection_evidence *out_evidence) {
	if (tempo == NULL || out_evidence == NULL) {
		return false;
	}
	*out_evidence = (struct bpma_tempo_selection_evidence){0};

	size_t candidate_count = 0;
	const struct bpma_tempo_candidate *candidates =
		bpma_tempo_candidates(tempo, &candidate_count);
	const struct bpma_tempo_candidate *selected =
		bpma_tempo_selected_candidate(tempo);
	if (candidates == NULL || selected == NULL) {
		return true;
	}

	float strongest_competitor = 0.0F;
	for (size_t index = 0; index < candidate_count; ++index) {
		if (&candidates[index] != selected &&
			candidates[index].harmonic_score >
				strongest_competitor) {
			strongest_competitor = candidates[index].harmonic_score;
		}
	}
	const float separation =
		fmaxf(0.0F, selected->harmonic_score - strongest_competitor);
	if (!isfinite(selected->prominence) || selected->prominence < 0.0F ||
		selected->prominence > 1.0F ||
		!isfinite(selected->harmonic_score) ||
		selected->harmonic_score < 0.0F ||
		selected->harmonic_score > 1.0F || !isfinite(separation) ||
		separation > 1.0F) {
		return false;
	}

	*out_evidence = (struct bpma_tempo_selection_evidence){
		.peak_prominence = selected->prominence,
		.candidate_separation = separation,
		.harmonic_strength = selected->harmonic_score,
	};
	return true;
}
