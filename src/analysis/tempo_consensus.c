#include "analysis/tempo_consensus.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
	BPMA_TEMPO_REGION_MINIMUM_ACTIVE_ONSETS = 4,
	BPMA_TEMPO_REGION_TARGET_ACTIVE_ONSETS = 8,
	BPMA_TEMPO_REGION_MINIMUM_DURATION_SECONDS = 8,
	BPMA_TEMPO_REGION_MINIMUM_ACTIVITY_SPAN_SECONDS = 4,
};

static const float BPMA_TEMPO_REGION_ACTIVE_LEVEL = 0.5F;
static const double BPMA_TEMPO_REGION_HARMONIC_WEIGHT = 0.60;
static const double BPMA_TEMPO_REGION_ACTIVITY_WEIGHT = 0.20;
static const double BPMA_TEMPO_REGION_SPAN_WEIGHT = 0.20;
static const double BPMA_TEMPO_CONFLICT_AGREEMENT = 0.60;

struct region_quality {
	double duration_seconds;
	double activity_span_seconds;
	size_t active_onset_count;
	bool usable;
};

struct tempo_group {
	double weighted_bpm_sum;
	double weight_sum;
	size_t region_count;
	size_t representative_lag;
};

struct region_layout {
	size_t size;
	size_t stride;
};

struct bpma_tempo_consensus {
	struct bpma_tempo *tempo;
	struct tempo_group *groups;
	uint32_t sample_rate;
	size_t hop_size;
	size_t region_size;
	size_t region_stride;
	size_t minimum_lag;
	size_t group_capacity;
};

static bool calculate_region_layout(const struct bpma_tempo_config *config,
	struct region_layout *out_layout) {
	const uint64_t numerator = (uint64_t)config->sample_rate *
				   BPMA_TEMPO_REGION_DURATION_SECONDS;
	const uint64_t hop_size = (uint64_t)config->hop_size;
	if (hop_size == 0 || numerator > UINT64_MAX - (hop_size - 1)) {
		return false;
	}
	const uint64_t size = (numerator + hop_size - 1) / hop_size;
	if (size == 0 || size > SIZE_MAX) {
		return false;
	}
	const size_t region_size = (size_t)size;
	const uint64_t stride_factor = 100 - BPMA_TEMPO_REGION_OVERLAP_PERCENT;
	if (stride_factor == 0 || size > UINT64_MAX / stride_factor) {
		return false;
	}
	const uint64_t stride_value = size * stride_factor / 100;
	if (stride_value == 0 || stride_value > SIZE_MAX) {
		return false;
	}
	out_layout->size = region_size;
	out_layout->stride = (size_t)stride_value;
	return true;
}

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
	struct region_layout layout = {0};
	if (!bpma_tempo_grid(tempo, &grid) ||
		!calculate_region_layout(config, &layout) ||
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
	consensus->sample_rate = config->sample_rate;
	consensus->hop_size = config->hop_size;
	consensus->region_size = layout.size;
	consensus->region_stride = layout.stride;
	consensus->minimum_lag = grid.minimum_lag;
	consensus->group_capacity = group_capacity;
	*out_consensus = consensus;
	return BPMA_TEMPO_OK;
}

static struct region_quality measure_region(
	const struct bpma_tempo_consensus *consensus, const float *envelope) {
	struct region_quality quality = {0};
	bool inside_onset = false;
	bool found_onset = false;
	size_t first_active = 0;
	size_t last_active = 0;

	for (size_t index = 0; index < consensus->region_size; ++index) {
		const bool active =
			envelope[index] >= BPMA_TEMPO_REGION_ACTIVE_LEVEL;
		if (active && !inside_onset) {
			++quality.active_onset_count;
		}
		if (active) {
			if (!found_onset) {
				first_active = index;
				found_onset = true;
			}
			last_active = index;
		}
		inside_onset = active;
	}

	quality.duration_seconds = (double)consensus->region_size *
				   (double)consensus->hop_size /
				   (double)consensus->sample_rate;
	if (found_onset) {
		quality.activity_span_seconds =
			(double)(last_active - first_active) *
			(double)consensus->hop_size /
			(double)consensus->sample_rate;
	}
	quality.usable =
		quality.duration_seconds >=
			(double)BPMA_TEMPO_REGION_MINIMUM_DURATION_SECONDS &&
		quality.active_onset_count >=
			BPMA_TEMPO_REGION_MINIMUM_ACTIVE_ONSETS &&
		quality.activity_span_seconds >=
			(double)BPMA_TEMPO_REGION_MINIMUM_ACTIVITY_SPAN_SECONDS;
	return quality;
}

static bool region_weight(const struct region_quality *quality,
	const struct bpma_tempo_candidate *candidate, double *out_weight) {
	const double activity = fmin(
		1.0, (double)quality->active_onset_count /
			     (double)BPMA_TEMPO_REGION_TARGET_ACTIVE_ONSETS);
	const double span =
		quality->duration_seconds > 0.0
			? fmin(1.0, quality->activity_span_seconds /
					    quality->duration_seconds)
			: 0.0;
	const double weight =
		BPMA_TEMPO_REGION_HARMONIC_WEIGHT * candidate->harmonic_score +
		BPMA_TEMPO_REGION_ACTIVITY_WEIGHT * activity +
		BPMA_TEMPO_REGION_SPAN_WEIGHT * span;
	if (!isfinite(weight) || weight <= 0.0 || weight > 1.0) {
		return false;
	}
	*out_weight = weight;
	return true;
}

static bool add_to_group(struct bpma_tempo_consensus *consensus,
	const struct bpma_tempo_candidate *candidate, double weight) {
	if (candidate->lag < consensus->minimum_lag ||
		candidate->lag - consensus->minimum_lag >=
			consensus->group_capacity) {
		return false;
	}
	const size_t index = candidate->lag - consensus->minimum_lag;
	struct tempo_group *group = &consensus->groups[index];
	group->weighted_bpm_sum += weight * candidate->bpm;
	group->weight_sum += weight;
	++group->region_count;
	group->representative_lag = candidate->lag;
	return isfinite(group->weighted_bpm_sum) && isfinite(group->weight_sum);
}

static bool analyze_region(struct bpma_tempo_consensus *consensus,
	const float *region, struct bpma_tempo_consensus_result *result,
	double *total_weight) {
	++result->region_count;
	const struct region_quality quality = measure_region(consensus, region);
	if (!quality.usable) {
		return true;
	}
	++result->usable_region_count;

	const enum bpma_tempo_status status = bpma_tempo_score(
		consensus->tempo, region, consensus->region_size);
	if (status != BPMA_TEMPO_OK) {
		return false;
	}
	const struct bpma_tempo_candidate *candidate =
		bpma_tempo_selected_candidate(consensus->tempo);
	if (candidate == NULL) {
		return true;
	}
	double weight = 0.0;
	if (!region_weight(&quality, candidate, &weight) ||
		!add_to_group(consensus, candidate, weight)) {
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
	if (!isfinite(bpm) || !isfinite(agreement) || agreement < 0.0 ||
		agreement > 1.0) {
		return false;
	}
	result->bpm = bpm;
	result->agreement = (float)agreement;
	result->agreeing_region_count = selected.region_count;
	result->valid = true;
	result->conflicting = agreement < BPMA_TEMPO_CONFLICT_AGREEMENT;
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
	if (envelope_count < consensus->region_size) {
		if (has_global_candidate) {
			out_result->bpm = global_bpm;
			out_result->valid = true;
			out_result->used_global_fallback = true;
		}
		return BPMA_TEMPO_OK;
	}

	double total_weight = 0.0;
	const size_t maximum_start = envelope_count - consensus->region_size;
	size_t start = 0;
	for (;;) {
		if (!analyze_region(consensus, &conditioned_envelope[start],
			    out_result, &total_weight)) {
			return BPMA_TEMPO_INVALID_DATA;
		}
		if (maximum_start - start < consensus->region_stride) {
			break;
		}
		start += consensus->region_stride;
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
