#include "analysis/tempo_tempogram.h"

#include "analysis/tempo_correlation.h"

#include <float.h>
#include <math.h>
#include <stdint.h>

enum {
	BPMA_TEMPO_TEMPOGRAM_WINDOW_SECONDS = 6,
};

static const double BPMA_TEMPO_TEMPOGRAM_TAU = 6.283185307179586476925286766559;
static const double BPMA_TEMPO_TEMPOGRAM_ROUNDOFF = 128.0 * DBL_EPSILON;

struct window_score_config {
	size_t count;
	double lag;
};

static bool envelope_is_valid(const float *envelope, size_t count) {
	for (size_t index = 0; index < count; ++index) {
		if (!isfinite(envelope[index]) || envelope[index] < 0.0F) {
			return false;
		}
	}
	return true;
}

static bool find_window_size(
	uint32_t sample_rate, size_t hop_size, size_t *out_size) {
	if (sample_rate == 0 || hop_size == 0 || out_size == NULL) {
		return false;
	}
	const uint64_t numerator =
		(uint64_t)sample_rate * BPMA_TEMPO_TEMPOGRAM_WINDOW_SECONDS;
	const uint64_t denominator = (uint64_t)hop_size;
	if (denominator == 0) {
		return false;
	}
	const uint64_t quotient = numerator / denominator;
	const uint64_t remainder = numerator % denominator;
	const uint64_t rounded =
		quotient + (remainder >= denominator - remainder ? 1U : 0U);
	if (rounded < 2U || rounded > SIZE_MAX) {
		return false;
	}
	*out_size = (size_t)rounded;
	return true;
}

static bool update_phase(double step_real, double step_imag, double *phase_real,
	double *phase_imag) {
	const double next_real =
		*phase_real * step_real - *phase_imag * step_imag;
	const double next_imag =
		*phase_imag * step_real + *phase_real * step_imag;
	if (!isfinite(next_real) || !isfinite(next_imag)) {
		return false;
	}
	*phase_real = next_real;
	*phase_imag = next_imag;
	return true;
}

static bool normalize_phase(double *phase_real, double *phase_imag) {
	const double magnitude = hypot(*phase_real, *phase_imag);
	if (!isfinite(magnitude) || magnitude <= 0.0) {
		return false;
	}
	*phase_real /= magnitude;
	*phase_imag /= magnitude;
	return isfinite(*phase_real) && isfinite(*phase_imag);
}

static bool score_window(const float *envelope,
	struct window_score_config config, double *out_score,
	bool *out_active) {
	const double angle = BPMA_TEMPO_TEMPOGRAM_TAU / config.lag;
	const double step_real = cos(angle);
	const double step_imag = -sin(angle);
	double phase_real = 1.0;
	double phase_imag = 0.0;
	double coefficient_real = 0.0;
	double coefficient_imag = 0.0;
	double total = 0.0;
	for (size_t index = 0; index < config.count; ++index) {
		const double window =
			0.5 -
			0.5 * cos(BPMA_TEMPO_TEMPOGRAM_TAU * (double)index /
				      (double)(config.count - 1));
		const double value = (double)envelope[index] * window;
		coefficient_real += value * phase_real;
		coefficient_imag += value * phase_imag;
		total += value;
		if (!isfinite(value) || !isfinite(coefficient_real) ||
			!isfinite(coefficient_imag) || !isfinite(total) ||
			!update_phase(step_real, step_imag, &phase_real,
				&phase_imag)) {
			return false;
		}
		if ((index & 255U) == 255U &&
			!normalize_phase(&phase_real, &phase_imag)) {
			return false;
		}
	}

	*out_active = total > 0.0;
	*out_score = *out_active
			     ? hypot(coefficient_real, coefficient_imag) / total
			     : 0.0;
	return isfinite(*out_score) && *out_score >= 0.0 &&
	       *out_score <= 1.0 + BPMA_TEMPO_TEMPOGRAM_ROUNDOFF;
}

bool bpma_tempo_tempogram_prepare(const float *envelope, size_t count,
	const struct bpma_tempo_tempogram_config *config,
	struct bpma_tempo_tempogram_context *out_context) {
	if (envelope == NULL || count < 2 || config == NULL ||
		out_context == NULL || !envelope_is_valid(envelope, count)) {
		return false;
	}
	size_t window_size = 0;
	if (!find_window_size(
		    config->sample_rate, config->hop_size, &window_size)) {
		return false;
	}
	window_size = window_size < count ? window_size : count;
	*out_context = (struct bpma_tempo_tempogram_context){
		.envelope = envelope,
		.count = count,
		.window_size = window_size,
		.stride = window_size / 2,
	};
	return out_context->stride > 0;
}

bool bpma_tempo_tempogram_score_prepared(
	const struct bpma_tempo_tempogram_context *context, double lag,
	float *out_score) {
	if (context == NULL || out_score == NULL || context->envelope == NULL ||
		context->count < 2 || context->window_size < 2 ||
		context->window_size > context->count || context->stride == 0 ||
		!isfinite(lag) || lag < 1.0 || lag >= (double)context->count) {
		return false;
	}

	const size_t final_start = context->count - context->window_size;
	double score_total = 0.0;
	size_t active_count = 0;
	for (size_t start = 0;;) {
		double window_score = 0.0;
		bool active = false;
		if (!score_window(context->envelope + start,
			    (struct window_score_config){
				    .count = context->window_size,
				    .lag = lag,
			    },
			    &window_score, &active)) {
			return false;
		}
		if (active) {
			score_total += fmin(1.0, window_score);
			++active_count;
		}
		if (start == final_start) {
			break;
		}
		start = final_start - start < context->stride
				? final_start
				: start + context->stride;
	}

	const double score =
		active_count > 0 ? score_total / (double)active_count : 0.0;
	if (!isfinite(score) || score < 0.0 || score > 1.0) {
		return false;
	}
	*out_score = (float)score;
	return true;
}

bool bpma_tempo_joint_score_prepared(
	const struct bpma_tempo_tempogram_context *context, double lag,
	float *out_score) {
	if (context == NULL || out_score == NULL) {
		return false;
	}
	float correlation = 0.0F;
	float tempogram = 0.0F;
	if (!bpma_tempo_correlation(
		    context->envelope, context->count, lag, &correlation) ||
		!bpma_tempo_tempogram_score_prepared(
			context, lag, &tempogram)) {
		return false;
	}
	const double score =
		sqrt(fmax(0.0, (double)correlation) * (double)tempogram);
	if (!isfinite(score) || score < 0.0 || score > 1.0) {
		return false;
	}
	*out_score = (float)score;
	return true;
}
