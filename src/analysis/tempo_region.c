#include "analysis/tempo_region.h"

#include "analysis/tempo_consensus.h"

#include <math.h>
#include <stdint.h>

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

bool bpma_tempo_region_calculate_layout(const struct bpma_tempo_config *config,
	struct bpma_tempo_region_layout *out_layout) {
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
	const uint64_t stride_factor = 100 - BPMA_TEMPO_REGION_OVERLAP_PERCENT;
	if (stride_factor == 0 || size > UINT64_MAX / stride_factor) {
		return false;
	}
	const uint64_t stride = size * stride_factor / 100;
	if (stride == 0 || stride > SIZE_MAX) {
		return false;
	}

	*out_layout = (struct bpma_tempo_region_layout){
		.sample_rate = config->sample_rate,
		.hop_size = config->hop_size,
		.size = (size_t)size,
		.stride = (size_t)stride,
	};
	return true;
}

struct bpma_tempo_region_quality bpma_tempo_region_measure(
	const struct bpma_tempo_region_layout *layout, const float *envelope) {
	struct bpma_tempo_region_quality quality = {0};
	bool inside_onset = false;
	bool found_onset = false;
	size_t first_active = 0;
	size_t last_active = 0;

	for (size_t index = 0; index < layout->size; ++index) {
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

	quality.duration_seconds = (double)layout->size *
				   (double)layout->hop_size /
				   (double)layout->sample_rate;
	if (found_onset) {
		quality.activity_span_seconds =
			(double)(last_active - first_active) *
			(double)layout->hop_size / (double)layout->sample_rate;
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

bool bpma_tempo_region_weight(const struct bpma_tempo_region_quality *quality,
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
