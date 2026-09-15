#include "analysis/tempo_vote.h"

#include "analysis/tempo_region.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
	BPMA_TEMPO_VOTE_CANDIDATES_PER_REGION = 2,
};

static const double BPMA_TEMPO_VOTE_CONFLICT_AGREEMENT = 0.60;
static const double BPMA_TEMPO_VOTE_ROUNDOFF = 64.0 * DBL_EPSILON;
// Matches the tempo-relation tolerance used by harmonic ranking
static const double BPMA_TEMPO_VOTE_CLASS_RATIO = 1.03;

struct vote_group {
	double weighted_bpm_sum;
	double weighted_peak_prominence_sum;
	double weighted_candidate_separation_sum;
	double weighted_harmonic_strength_sum;
	double weight_sum;
	size_t region_count;
	size_t representative_lag;
};

struct bpma_tempo_vote {
	struct bpma_tempo *tempo;
	struct vote_group *groups;
	struct bpma_tempo_region_layout region;
	double class_floor_bpm;
	double class_ceiling_bpm;
	size_t group_capacity;
};

enum bpma_tempo_status bpma_tempo_vote_create(
	const struct bpma_tempo_config *config,
	struct bpma_tempo_vote **out_vote) {
	if (config == NULL || out_vote == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	*out_vote = NULL;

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

	const double class_floor_bpm = config->minimum_bpm;
	const double class_ceiling_bpm = class_floor_bpm * 2.0;
	if (!isfinite(class_ceiling_bpm)) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	const double class_span = log(class_ceiling_bpm / class_floor_bpm) /
				  log(BPMA_TEMPO_VOTE_CLASS_RATIO);
	if (!isfinite(class_span) || class_span < 0.0 ||
		class_span > (double)(SIZE_MAX - 1)) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	const size_t group_capacity = (size_t)ceil(class_span) + 1;
	if (group_capacity > SIZE_MAX / sizeof(struct vote_group)) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	struct bpma_tempo_vote *vote = calloc(1, sizeof(*vote));
	if (vote == NULL) {
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_OUT_OF_MEMORY;
	}
	vote->groups = calloc(group_capacity, sizeof(*vote->groups));
	if (vote->groups == NULL) {
		free(vote);
		bpma_tempo_destroy(tempo);
		return BPMA_TEMPO_OUT_OF_MEMORY;
	}

	vote->tempo = tempo;
	vote->region = layout;
	vote->class_floor_bpm = class_floor_bpm;
	vote->class_ceiling_bpm = class_ceiling_bpm;
	vote->group_capacity = group_capacity;
	*out_vote = vote;
	return BPMA_TEMPO_OK;
}

static bool candidate_precedes(const struct bpma_tempo_candidate *candidate,
	const struct bpma_tempo_candidate *other) {
	return candidate->harmonic_score > other->harmonic_score ||
	       (candidate->harmonic_score == other->harmonic_score &&
		       (candidate->score > other->score ||
			       (candidate->score == other->score &&
				       candidate->lag < other->lag)));
}

static bool candidate_is_distinct(const struct bpma_tempo_candidate *candidate,
	const struct bpma_tempo_candidate *const *selected,
	size_t selected_count) {
	for (size_t index = 0; index < selected_count; ++index) {
		if (bpma_tempo_classify_relation(selected[index]->bpm,
			    candidate->bpm) != BPMA_TEMPO_UNRELATED) {
			return false;
		}
	}
	return true;
}

static size_t select_candidates(const struct bpma_tempo_candidate *candidates,
	size_t candidate_count,
	const struct bpma_tempo_candidate **out_candidates) {
	size_t selected_count = 0;
	while (selected_count < BPMA_TEMPO_VOTE_CANDIDATES_PER_REGION) {
		const struct bpma_tempo_candidate *best = NULL;
		for (size_t index = 0; index < candidate_count; ++index) {
			const struct bpma_tempo_candidate *candidate =
				&candidates[index];
			if (candidate_is_distinct(candidate, out_candidates,
				    selected_count) &&
				(best == NULL ||
					candidate_precedes(candidate, best))) {
				best = candidate;
			}
		}
		if (best == NULL) {
			break;
		}
		out_candidates[selected_count++] = best;
	}
	return selected_count;
}

static float candidate_separation(const struct bpma_tempo_candidate *candidate,
	const struct bpma_tempo_candidate *candidates, size_t candidate_count) {
	float competitor = 0.0F;
	for (size_t index = 0; index < candidate_count; ++index) {
		if (&candidates[index] != candidate &&
			bpma_tempo_classify_relation(
				candidate->bpm, candidates[index].bpm) ==
				BPMA_TEMPO_UNRELATED) {
			competitor = fmaxf(
				competitor, candidates[index].harmonic_score);
		}
	}
	return fmaxf(0.0F, candidate->harmonic_score - competitor);
}

static bool add_candidate(struct bpma_tempo_vote *vote,
	const struct bpma_tempo_candidate *candidate, float separation,
	double weight) {
	double bpm = candidate->bpm;
	while (bpm > vote->class_ceiling_bpm) {
		bpm *= 0.5;
	}
	const double class_position = log(bpm / vote->class_floor_bpm) /
				      log(BPMA_TEMPO_VOTE_CLASS_RATIO);
	if (!isfinite(class_position) || class_position < 0.0 ||
		class_position > (double)SIZE_MAX) {
		return false;
	}
	const size_t class_index = (size_t)llround(class_position);
	if (class_index >= vote->group_capacity) {
		return false;
	}
	struct vote_group *group = &vote->groups[class_index];
	group->weighted_bpm_sum += weight * bpm;
	group->weighted_peak_prominence_sum += weight * candidate->prominence;
	group->weighted_candidate_separation_sum += weight * separation;
	group->weighted_harmonic_strength_sum +=
		weight * candidate->harmonic_score;
	group->weight_sum += weight;
	++group->region_count;
	group->representative_lag = class_index;
	return isfinite(group->weighted_bpm_sum) &&
	       isfinite(group->weighted_peak_prominence_sum) &&
	       isfinite(group->weighted_candidate_separation_sum) &&
	       isfinite(group->weighted_harmonic_strength_sum) &&
	       isfinite(group->weight_sum);
}

static bool analyze_region(struct bpma_tempo_vote *vote, const float *region,
	struct bpma_tempo_consensus_result *result) {
	++result->region_count;
	const struct bpma_tempo_region_quality quality =
		bpma_tempo_region_measure(&vote->region, region);
	if (!quality.usable) {
		return true;
	}
	++result->usable_region_count;
	if (bpma_tempo_score(vote->tempo, region, vote->region.size) !=
		BPMA_TEMPO_OK) {
		return false;
	}

	size_t candidate_count = 0;
	const struct bpma_tempo_candidate *candidates =
		bpma_tempo_candidates(vote->tempo, &candidate_count);
	if (candidates == NULL) {
		return true;
	}
	const struct bpma_tempo_candidate
		*selected[BPMA_TEMPO_VOTE_CANDIDATES_PER_REGION] = {0};
	const size_t selected_count =
		select_candidates(candidates, candidate_count, selected);
	for (size_t index = 0; index < selected_count; ++index) {
		double weight = 0.0;
		if (!bpma_tempo_region_weight(
			    &quality, selected[index], &weight) ||
			!add_candidate(vote, selected[index],
				candidate_separation(selected[index],
					candidates, candidate_count),
				weight)) {
			return false;
		}
	}
	if (selected_count > 0) {
		++result->contributing_region_count;
	}
	return true;
}

static bool group_precedes(
	const struct vote_group *group, const struct vote_group *other) {
	return group->region_count > other->region_count ||
	       (group->region_count == other->region_count &&
		       (group->weight_sum > other->weight_sum ||
			       (group->weight_sum == other->weight_sum &&
				       group->representative_lag <
					       other->representative_lag)));
}

static bool finalize_vote(const struct bpma_tempo_vote *vote,
	struct bpma_tempo_consensus_result *result) {
	if (result->contributing_region_count == 0) {
		return true;
	}
	struct vote_group selected = {0};
	for (size_t index = 0; index < vote->group_capacity; ++index) {
		if (vote->groups[index].region_count == 0) {
			continue;
		}
		const struct vote_group group = vote->groups[index];
		if (selected.region_count == 0 ||
			group_precedes(&group, &selected)) {
			selected = group;
		}
	}

	const double bpm = selected.weighted_bpm_sum / selected.weight_sum;
	const double agreement = (double)selected.region_count /
				 (double)result->contributing_region_count;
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
		agreement > 1.0 + BPMA_TEMPO_VOTE_ROUNDOFF ||
		peak_prominence < 0.0 ||
		peak_prominence > 1.0 + BPMA_TEMPO_VOTE_ROUNDOFF ||
		candidate_separation < 0.0 ||
		candidate_separation > 1.0 + BPMA_TEMPO_VOTE_ROUNDOFF ||
		harmonic_strength < 0.0 ||
		harmonic_strength > 1.0 + BPMA_TEMPO_VOTE_ROUNDOFF) {
		return false;
	}
	result->bpm = bpm;
	result->agreement = (float)fmin(1.0, agreement);
	result->peak_prominence = (float)fmin(1.0, peak_prominence);
	result->candidate_separation = (float)fmin(1.0, candidate_separation);
	result->harmonic_strength = (float)fmin(1.0, harmonic_strength);
	result->agreeing_region_count = selected.region_count;
	result->valid = true;
	result->conflicting =
		result->agreement < BPMA_TEMPO_VOTE_CONFLICT_AGREEMENT;
	return true;
}

enum bpma_tempo_status bpma_tempo_vote_analyze(struct bpma_tempo_vote *vote,
	const float *conditioned_envelope, size_t envelope_count,
	struct bpma_tempo_consensus_result *out_result) {
	if (vote == NULL || conditioned_envelope == NULL ||
		out_result == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	*out_result = (struct bpma_tempo_consensus_result){0};
	memset(vote->groups, 0, vote->group_capacity * sizeof(*vote->groups));
	if (envelope_count < vote->region.size) {
		return BPMA_TEMPO_OK;
	}

	const size_t maximum_start = envelope_count - vote->region.size;
	size_t start = 0;
	for (;;) {
		if (!analyze_region(
			    vote, &conditioned_envelope[start], out_result)) {
			return BPMA_TEMPO_INVALID_DATA;
		}
		if (maximum_start - start < vote->region.stride) {
			break;
		}
		start += vote->region.stride;
	}
	if (start != maximum_start &&
		!analyze_region(vote, &conditioned_envelope[maximum_start],
			out_result)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	return finalize_vote(vote, out_result) ? BPMA_TEMPO_OK
					       : BPMA_TEMPO_INVALID_DATA;
}

void bpma_tempo_vote_destroy(struct bpma_tempo_vote *vote) {
	if (vote == NULL) {
		return;
	}
	bpma_tempo_destroy(vote->tempo);
	free(vote->groups);
	free(vote);
}
