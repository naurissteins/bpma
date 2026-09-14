#include "analysis/tempo_consensus.h"

#include "analysis/tempo_evidence.h"
#include "analysis/tempo_region.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double BPMA_TEMPO_CONFLICT_AGREEMENT = 0.60;
static const double BPMA_TEMPO_CONSENSUS_ROUNDOFF = 64.0 * DBL_EPSILON;

struct tempo_group {
	double weighted_bpm_sum;
	double weighted_peak_prominence_sum;
	double weighted_candidate_separation_sum;
	double weighted_harmonic_strength_sum;
	double weight_sum;
	size_t region_count;
	size_t representative_lag;
};

struct bpma_tempo_consensus {
	struct bpma_tempo *tempo;
	struct tempo_group *groups;
	struct bpma_tempo_region_layout region;
	size_t minimum_lag;
	size_t group_capacity;
};

enum bpma_tempo_status bpma_tempo_consensus_create(
	const struct bpma_tempo_config *config,
	struct bpma_tempo_consensus **out_consensus) {
	if (config == NULL || out_consensus == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	*out_consensus = NULL;

	struct bpma_tempo *tempo = NULL;
	enum bpma_tempo_status status = bpma_tempo_create(config, &tempo);
	if (status != BPMA_TEMPO_OK) {
		return status;
	}
	struct bpma_tempo_grid grid = {0};
	struct bpma_tempo_region_layout layout = {0};
	if (!bpma_tempo_grid(tempo, &grid) ||
		!bpma_tempo_region_calculate_layout(config, &layout) ||
		layout.size <= grid.maximum_lag ||
		layout.size - grid.maximum_lag < 2) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}

	const size_t group_capacity = grid.maximum_lag - grid.minimum_lag + 1;
	if (group_capacity > SIZE_MAX / sizeof(struct tempo_group)) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	struct bpma_tempo_consensus *consensus = calloc(1, sizeof(*consensus));
	if (consensus == NULL) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_OUT_OF_MEMORY;
	}
	consensus->groups = calloc(group_capacity, sizeof(*consensus->groups));
	if (consensus->groups == NULL) {
		free(consensus);
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_OUT_OF_MEMORY;
	}

	consensus->tempo = tempo;
	consensus->region = layout;
	consensus->minimum_lag = grid.minimum_lag;
	consensus->group_capacity = group_capacity;
	*out_consensus = consensus;
	return BPMA_TEMPO_OK;
}

static bool add_to_group(struct bpma_tempo_consensus *consensus,
	const struct bpma_tempo_candidate *candidate,
	const struct bpma_tempo_selection_evidence *evidence, double weight) {
	if (candidate->lag < consensus->minimum_lag ||
		candidate->lag - consensus->minimum_lag >=
			consensus->group_capacity) {
		return false;
	}
	const size_t index = candidate->lag - consensus->minimum_lag;
	struct tempo_group *group = &consensus->groups[index];
	group->weighted_bpm_sum += weight * candidate->bpm;
	group->weighted_peak_prominence_sum +=
		weight * evidence->peak_prominence;
	group->weighted_candidate_separation_sum +=
		weight * evidence->candidate_separation;
	group->weighted_harmonic_strength_sum +=
		weight * evidence->harmonic_strength;
	group->weight_sum += weight;
	++group->region_count;
	group->representative_lag = candidate->lag;
	return isfinite(group->weighted_bpm_sum) &&
	       isfinite(group->weighted_peak_prominence_sum) &&
	       isfinite(group->weighted_candidate_separation_sum) &&
	       isfinite(group->weighted_harmonic_strength_sum) &&
	       isfinite(group->weight_sum);
}

static bool analyze_region(struct bpma_tempo_consensus *consensus,
	const float *region, struct bpma_tempo_consensus_result *result,
	double *total_weight) {
	++result->region_count;
	const struct bpma_tempo_region_quality quality =
		bpma_tempo_region_measure(&consensus->region, region);
	if (!quality.usable) {
		return true;
	}
	++result->usable_region_count;

	const enum bpma_tempo_status status = bpma_tempo_score(
		consensus->tempo, region, consensus->region.size);
	if (status != BPMA_TEMPO_OK) {
		return false;
	}
	const struct bpma_tempo_candidate *candidate =
		bpma_tempo_selected_candidate(consensus->tempo);
	if (candidate == NULL) {
		return true;
	}
	struct bpma_tempo_selection_evidence evidence = {0};
	double weight = 0.0;
	if (!bpma_tempo_measure_selection_evidence(
		    consensus->tempo, &evidence) ||
		!bpma_tempo_region_weight(&quality, candidate, &weight) ||
		!add_to_group(consensus, candidate, &evidence, weight)) {
		return false;
	}
	*total_weight += weight;
	++result->contributing_region_count;
	return isfinite(*total_weight);
}

static bool group_precedes(
	const struct tempo_group *group, const struct tempo_group *other) {
	return group->weight_sum > other->weight_sum ||
	       (group->weight_sum == other->weight_sum &&
		       (group->region_count > other->region_count ||
			       (group->region_count == other->region_count &&
				       group->representative_lag <
					       other->representative_lag)));
}

static struct tempo_group compatible_group(
	const struct bpma_tempo_consensus *consensus, size_t anchor) {
	const struct tempo_group *anchor_group = &consensus->groups[anchor];
	const double anchor_bpm =
		anchor_group->weighted_bpm_sum / anchor_group->weight_sum;
	struct tempo_group combined = {
		.representative_lag = consensus->minimum_lag + anchor,
	};
	for (size_t index = 0; index < consensus->group_capacity; ++index) {
		const struct tempo_group *group = &consensus->groups[index];
		if (group->region_count == 0) {
			continue;
		}
		const double group_bpm =
			group->weighted_bpm_sum / group->weight_sum;
		if (bpma_tempo_classify_relation(anchor_bpm, group_bpm) ==
			BPMA_TEMPO_SAME_TIME) {
			combined.weighted_bpm_sum += group->weighted_bpm_sum;
			combined.weighted_peak_prominence_sum +=
				group->weighted_peak_prominence_sum;
			combined.weighted_candidate_separation_sum +=
				group->weighted_candidate_separation_sum;
			combined.weighted_harmonic_strength_sum +=
				group->weighted_harmonic_strength_sum;
			combined.weight_sum += group->weight_sum;
			combined.region_count += group->region_count;
		}
	}
	return combined;
}

static bool finalize_consensus(struct bpma_tempo_consensus *consensus,
	double total_weight, struct bpma_tempo_consensus_result *result) {
	if (total_weight == 0.0) {
		return true;
	}
	struct tempo_group selected = {0};
	for (size_t index = 0; index < consensus->group_capacity; ++index) {
		if (consensus->groups[index].region_count == 0) {
			continue;
		}
		const struct tempo_group group =
			compatible_group(consensus, index);
		if (selected.region_count == 0 ||
			group_precedes(&group, &selected)) {
			selected = group;
		}
	}

	const double bpm = selected.weighted_bpm_sum / selected.weight_sum;
	const double agreement = selected.weight_sum / total_weight;
	const double peak_prominence =
		selected.weighted_peak_prominence_sum / selected.weight_sum;
	const double candidate_separation =
		selected.weighted_candidate_separation_sum /
		selected.weight_sum;
	const double harmonic_strength =
		selected.weighted_harmonic_strength_sum / selected.weight_sum;
	if (!isfinite(bpm) || !isfinite(agreement) ||
		!isfinite(peak_prominence) || !isfinite(candidate_separation) ||
		!isfinite(harmonic_strength) || agreement < 0.0 ||
		agreement > 1.0 + BPMA_TEMPO_CONSENSUS_ROUNDOFF ||
		peak_prominence < 0.0 ||
		peak_prominence > 1.0 + BPMA_TEMPO_CONSENSUS_ROUNDOFF ||
		candidate_separation < 0.0 ||
		candidate_separation > 1.0 + BPMA_TEMPO_CONSENSUS_ROUNDOFF ||
		harmonic_strength < 0.0 ||
		harmonic_strength > 1.0 + BPMA_TEMPO_CONSENSUS_ROUNDOFF) {
		return false;
	}
	// Compatible and total weights can differ by one rounding step
	result->bpm = bpm;
	result->agreement = (float)fmin(1.0, agreement);
	result->peak_prominence = (float)fmin(1.0, peak_prominence);
	result->candidate_separation = (float)fmin(1.0, candidate_separation);
	result->harmonic_strength = (float)fmin(1.0, harmonic_strength);
	result->agreeing_region_count = selected.region_count;
	result->valid = true;
	result->conflicting = result->agreement < BPMA_TEMPO_CONFLICT_AGREEMENT;
	return true;
}

enum bpma_tempo_status bpma_tempo_consensus_analyze(
	struct bpma_tempo_consensus *consensus,
	const float *conditioned_envelope, size_t envelope_count,
	struct bpma_tempo_consensus_result *out_result) {
	if (consensus == NULL || conditioned_envelope == NULL ||
		out_result == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	*out_result = (struct bpma_tempo_consensus_result){0};
	memset(consensus->groups, 0,
		consensus->group_capacity * sizeof(*consensus->groups));

	enum bpma_tempo_status status = bpma_tempo_score(
		consensus->tempo, conditioned_envelope, envelope_count);
	if (status != BPMA_TEMPO_OK) {
		return status;
	}
	const struct bpma_tempo_candidate *global_candidate =
		bpma_tempo_selected_candidate(consensus->tempo);
	const bool has_global_candidate = global_candidate != NULL;
	const double global_bpm =
		has_global_candidate ? global_candidate->bpm : 0.0;
	struct bpma_tempo_selection_evidence global_evidence = {0};
	if (has_global_candidate &&
		!bpma_tempo_measure_selection_evidence(
			consensus->tempo, &global_evidence)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	if (envelope_count < consensus->region.size) {
		if (has_global_candidate) {
			out_result->bpm = global_bpm;
			out_result->peak_prominence =
				global_evidence.peak_prominence;
			out_result->candidate_separation =
				global_evidence.candidate_separation;
			out_result->harmonic_strength =
				global_evidence.harmonic_strength;
			out_result->valid = true;
			out_result->used_global_fallback = true;
		}
		return BPMA_TEMPO_OK;
	}

	double total_weight = 0.0;
	const size_t maximum_start = envelope_count - consensus->region.size;
	size_t start = 0;
	for (;;) {
		if (!analyze_region(consensus, &conditioned_envelope[start],
			    out_result, &total_weight)) {
			return BPMA_TEMPO_INVALID_DATA;
		}
		if (maximum_start - start < consensus->region.stride) {
			break;
		}
		start += consensus->region.stride;
	}
	if (start != maximum_start &&
		!analyze_region(consensus, &conditioned_envelope[maximum_start],
			out_result, &total_weight)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	if (!finalize_consensus(consensus, total_weight, out_result)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	return BPMA_TEMPO_OK;
}

void bpma_tempo_consensus_destroy(struct bpma_tempo_consensus *consensus) {
	if (consensus == NULL) {
		return;
	}
	bpma_tempo_destroy(consensus->tempo);
	free(consensus->groups);
	free(consensus);
}
