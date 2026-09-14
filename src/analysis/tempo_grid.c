#include "analysis/tempo_grid.h"

#include <float.h>
#include <math.h>

static const float BPMA_TEMPO_GRID_EVENT_LEVEL = 0.5F;
static const double BPMA_TEMPO_GRID_TOLERANCE_RATIO = 0.08;
static const double BPMA_TEMPO_GRID_ROUNDOFF = 128.0 * DBL_EPSILON;

struct grid_match {
	double alignment;
	double event_strength;
};

struct grid_position {
	double position;
	double tolerance;
};

struct phase_config {
	double lag;
	double phase;
	double tolerance;
	double total_event_strength;
};

struct phase_anchor {
	size_t index;
	float strength;
};

static bool envelope_is_valid(const float *envelope, size_t count) {
	for (size_t index = 0; index < count; ++index) {
		if (!isfinite(envelope[index]) || envelope[index] < 0.0F) {
			return false;
		}
	}
	return true;
}

static bool is_event(const float *envelope, size_t count, size_t index) {
	const float value = envelope[index];
	if (value < BPMA_TEMPO_GRID_EVENT_LEVEL) {
		return false;
	}
	const bool above_left = index == 0 || value > envelope[index - 1];
	const bool above_right =
		index + 1 == count || value >= envelope[index + 1];
	return above_left && above_right;
}

static struct grid_match strongest_match(
	const float *envelope, size_t count, struct grid_position target) {
	const double lower_value =
		fmax(0.0, ceil(target.position - target.tolerance));
	const double upper_value = fmin(
		(double)(count - 1), floor(target.position + target.tolerance));
	struct grid_match strongest = {0};
	if (upper_value < lower_value) {
		return strongest;
	}

	const size_t lower = (size_t)lower_value;
	const size_t upper = (size_t)upper_value;
	for (size_t index = lower; index <= upper; ++index) {
		if (!is_event(envelope, count, index)) {
			continue;
		}
		const double distance = fabs((double)index - target.position);
		const double alignment =
			fmax(0.0, 1.0 - distance / target.tolerance);
		const double strength = (double)envelope[index];
		if (alignment * strength >
			strongest.alignment * strongest.event_strength) {
			strongest = (struct grid_match){
				.alignment = alignment,
				.event_strength = strength,
			};
		}
	}
	return strongest;
}

static double score_phase(
	const float *envelope, size_t count, struct phase_config config) {
	double matched_strength = 0.0;
	double matched_slots = 0.0;
	size_t slot_count = 0;
	for (size_t slot = 0; slot < count; ++slot) {
		const double position =
			config.phase + (double)slot * config.lag;
		if (!isfinite(position) || position >= (double)count) {
			break;
		}
		const struct grid_match match = strongest_match(envelope, count,
			(struct grid_position){
				.position = position,
				.tolerance = config.tolerance,
			});
		matched_strength += match.alignment * match.event_strength;
		matched_slots += match.alignment;
		++slot_count;
	}
	if (slot_count == 0 || matched_strength == 0.0) {
		return 0.0;
	}
	const double precision = matched_strength / config.total_event_strength;
	const double recall = matched_slots / (double)slot_count;
	const double denominator = precision + recall;
	return denominator > 0.0 ? 2.0 * precision * recall / denominator : 0.0;
}

static void retain_phase_anchor(struct bpma_tempo_grid_context *context,
	struct phase_anchor candidate) {
	if (context->anchor_count < BPMA_TEMPO_GRID_MAXIMUM_PHASE_ANCHORS) {
		context->anchor_indices[context->anchor_count] =
			candidate.index;
		context->anchor_strengths[context->anchor_count] =
			candidate.strength;
		++context->anchor_count;
		return;
	}

	size_t weakest = 0;
	for (size_t anchor = 1; anchor < BPMA_TEMPO_GRID_MAXIMUM_PHASE_ANCHORS;
		++anchor) {
		if (context->anchor_strengths[anchor] <
			context->anchor_strengths[weakest]) {
			weakest = anchor;
		}
	}
	if (candidate.strength > context->anchor_strengths[weakest]) {
		context->anchor_indices[weakest] = candidate.index;
		context->anchor_strengths[weakest] = candidate.strength;
	}
}

bool bpma_tempo_grid_prepare(const float *envelope, size_t count,
	struct bpma_tempo_grid_context *out_context) {
	if (envelope == NULL || count == 0 || out_context == NULL ||
		!envelope_is_valid(envelope, count)) {
		return false;
	}

	*out_context = (struct bpma_tempo_grid_context){
		.envelope = envelope,
		.count = count,
	};
	for (size_t index = 0; index < count; ++index) {
		if (is_event(envelope, count, index)) {
			out_context->total_event_strength +=
				(double)envelope[index];
			retain_phase_anchor(out_context,
				(struct phase_anchor){
					.index = index,
					.strength = envelope[index],
				});
		}
	}
	return isfinite(out_context->total_event_strength);
}

bool bpma_tempo_grid_score_prepared(
	const struct bpma_tempo_grid_context *context, double lag,
	float *out_score) {
	if (context == NULL || out_score == NULL || context->envelope == NULL ||
		context->count == 0 || !isfinite(lag) || lag < 1.0 ||
		lag >= (double)context->count ||
		!isfinite(context->total_event_strength) ||
		context->total_event_strength < 0.0 ||
		context->anchor_count > BPMA_TEMPO_GRID_MAXIMUM_PHASE_ANCHORS) {
		return false;
	}
	if (context->total_event_strength == 0.0) {
		*out_score = 0.0F;
		return true;
	}

	const double tolerance = fmin(
		fmax(1.0, lag * BPMA_TEMPO_GRID_TOLERANCE_RATIO), lag * 0.49);
	double strongest = 0.0;
	for (size_t anchor = 0; anchor < context->anchor_count; ++anchor) {
		const double phase =
			fmod((double)context->anchor_indices[anchor], lag);
		strongest = fmax(strongest,
			score_phase(context->envelope, context->count,
				(struct phase_config){
					.lag = lag,
					.phase = phase,
					.tolerance = tolerance,
					.total_event_strength =
						context->total_event_strength,
				}));
	}
	if (!isfinite(strongest) || strongest < 0.0 ||
		strongest > 1.0 + BPMA_TEMPO_GRID_ROUNDOFF) {
		return false;
	}
	*out_score = (float)fmin(1.0, strongest);
	return true;
}

bool bpma_tempo_grid_score(
	const float *envelope, size_t count, double lag, float *out_score) {
	struct bpma_tempo_grid_context context = {0};
	return bpma_tempo_grid_prepare(envelope, count, &context) &&
	       bpma_tempo_grid_score_prepared(&context, lag, out_score);
}
