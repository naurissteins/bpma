#include "analysis/condition.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

enum {
	BPMA_CONDITION_BASELINE_HALF_WINDOW_MS = 500,
	BPMA_CONDITION_MINIMUM_DURATION_MS = 8000,
	BPMA_CONDITION_MINIMUM_ACTIVE_ONSETS = 4,
	BPMA_CONDITION_MINIMUM_ACTIVITY_SPAN_MS = 4000,
	BPMA_CONDITION_ROUNDOFF_EPSILON_MULTIPLIER = 8,
};

static const float BPMA_CONDITION_ACTIVE_LEVEL = 0.5F;

static size_t baseline_radius(const struct bpma_condition_config *config) {
	const uint64_t numerator = (uint64_t)config->sample_rate *
				   BPMA_CONDITION_BASELINE_HALF_WINDOW_MS;
	const uint64_t denominator = (uint64_t)config->hop_size * 1000;
	return (size_t)((numerator + denominator - 1) / denominator);
}

static bool raw_values_are_valid(const float *raw, size_t count) {
	for (size_t index = 0; index < count; ++index) {
		if (!isfinite(raw[index]) || raw[index] < 0.0F) {
			return false;
		}
	}
	return true;
}

static enum bpma_condition_status remove_local_baseline(const float *raw,
	size_t count, size_t radius, float *conditioned,
	double *out_square_sum) {
	size_t left = 0;
	size_t right = radius + 1 < count ? radius + 1 : count;
	double window_sum = 0.0;
	double square_sum = 0.0;

	for (size_t index = left; index < right; ++index) {
		window_sum += (double)raw[index];
	}

	for (size_t index = 0; index < count; ++index) {
		const double baseline = window_sum / (double)(right - left);
		const double excess = (double)raw[index] - baseline;
		const double roundoff =
			(double)BPMA_CONDITION_ROUNDOFF_EPSILON_MULTIPLIER *
			FLT_EPSILON * fmax((double)raw[index], baseline);
		const double value = excess > roundoff ? excess : 0.0;
		if (!isfinite(value) || value > FLT_MAX) {
			return BPMA_CONDITION_NONFINITE_DATA;
		}
		conditioned[index] = (float)value;
		square_sum += value * value;
		if (index == count - 1) {
			break;
		}

		const size_t next_index = index + 1;
		const size_t next_left =
			next_index > radius ? next_index - radius : 0;
		const size_t next_right =
			next_index < count && radius < count - next_index - 1
				? next_index + radius + 1
				: count;
		while (left < next_left) {
			window_sum -= (double)raw[left];
			++left;
		}
		while (right < next_right) {
			window_sum += (double)raw[right];
			++right;
		}
	}

	if (!isfinite(square_sum)) {
		return BPMA_CONDITION_NONFINITE_DATA;
	}
	*out_square_sum = square_sum;
	return BPMA_CONDITION_OK;
}

static enum bpma_condition_status normalize_envelope(
	float *conditioned, size_t count, double square_sum, double *out_rms) {
	if (square_sum == 0.0) {
		*out_rms = 0.0;
		return BPMA_CONDITION_OK;
	}

	const double rms = sqrt(square_sum / (double)count);
	if (!isfinite(rms) || rms <= 0.0) {
		return BPMA_CONDITION_NONFINITE_DATA;
	}
	for (size_t index = 0; index < count; ++index) {
		const double normalized = (double)conditioned[index] / rms;
		if (!isfinite(normalized) || normalized > FLT_MAX) {
			return BPMA_CONDITION_NONFINITE_DATA;
		}
		conditioned[index] = (float)normalized;
	}
	*out_rms = rms;
	return BPMA_CONDITION_OK;
}

static void measure_quality(const struct bpma_condition_config *config,
	const float *conditioned, size_t count,
	struct bpma_signal_quality *quality) {
	bool inside_onset = false;
	bool found_onset = false;
	size_t first_active = 0;
	size_t last_active = 0;

	for (size_t index = 0; index < count; ++index) {
		const bool active =
			conditioned[index] >= BPMA_CONDITION_ACTIVE_LEVEL;
		if (active && !inside_onset) {
			++quality->active_onset_count;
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

	quality->analyzed_duration_seconds = (double)count *
					     (double)config->hop_size /
					     (double)config->sample_rate;
	if (found_onset) {
		quality->activity_span_seconds =
			(double)(last_active - first_active) *
			(double)config->hop_size / (double)config->sample_rate;
	}

	const double minimum_duration =
		(double)BPMA_CONDITION_MINIMUM_DURATION_MS / 1000.0;
	const double minimum_activity_span =
		(double)BPMA_CONDITION_MINIMUM_ACTIVITY_SPAN_MS / 1000.0;
	quality->usable =
		quality->analyzed_duration_seconds >= minimum_duration &&
		quality->active_onset_count >=
			BPMA_CONDITION_MINIMUM_ACTIVE_ONSETS &&
		quality->activity_span_seconds >= minimum_activity_span;
}

enum bpma_condition_status bpma_condition_envelope(
	const struct bpma_condition_config *config, const float *raw,
	size_t count, float *conditioned,
	struct bpma_signal_quality *out_quality) {
	if (config == NULL || out_quality == NULL ||
		(count > 0 && (raw == NULL || conditioned == NULL ||
				      raw == conditioned))) {
		return BPMA_CONDITION_INVALID_ARGUMENT;
	}
	*out_quality = (struct bpma_signal_quality){0};
	if (config->sample_rate == 0 || config->hop_size == 0 ||
		config->hop_size > config->sample_rate) {
		return BPMA_CONDITION_UNSUPPORTED_CONFIGURATION;
	}
	if (count == 0) {
		return BPMA_CONDITION_OK;
	}
	if (!raw_values_are_valid(raw, count)) {
		return BPMA_CONDITION_NONFINITE_DATA;
	}

	double square_sum = 0.0;
	enum bpma_condition_status status = remove_local_baseline(
		raw, count, baseline_radius(config), conditioned, &square_sum);
	if (status != BPMA_CONDITION_OK) {
		return status;
	}
	status = normalize_envelope(conditioned, count, square_sum,
		&out_quality->normalization_rms);
	if (status != BPMA_CONDITION_OK) {
		return status;
	}
	measure_quality(config, conditioned, count, out_quality);
	return BPMA_CONDITION_OK;
}
