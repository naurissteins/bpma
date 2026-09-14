#include "analysis/tempo_interval.h"

#include <float.h>
#include <math.h>

enum {
	BPMA_TEMPO_INTERVAL_MULTIPLE_COUNT = 4,
};

static const float BPMA_TEMPO_INTERVAL_EVENT_LEVEL = 0.5F;
static const double BPMA_TEMPO_INTERVAL_TOLERANCE_RATIO = 0.08;
static const double BPMA_TEMPO_INTERVAL_ROUNDOFF = 128.0 * DBL_EPSILON;
static const double BPMA_TEMPO_INTERVAL_MULTIPLE_WEIGHTS[] = {
	1.0,
	0.5,
	0.25,
	0.125,
};

struct event_target {
	double position;
	double tolerance;
	double leading;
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
	if (value < BPMA_TEMPO_INTERVAL_EVENT_LEVEL) {
		return false;
	}
	const bool above_left = index == 0 || value > envelope[index - 1];
	const bool above_right =
		index + 1 == count || value >= envelope[index + 1];
	return above_left && above_right;
}

static double event_match(
	const float *envelope, size_t count, struct event_target target) {
	const double lower_value =
		fmax(0.0, ceil(target.position - target.tolerance));
	const double upper_value = fmin(
		(double)(count - 1), floor(target.position + target.tolerance));
	if (upper_value < lower_value) {
		return 0.0;
	}

	double strongest = 0.0;
	const size_t lower = (size_t)lower_value;
	const size_t upper = (size_t)upper_value;
	for (size_t index = lower; index <= upper; ++index) {
		if (!is_event(envelope, count, index)) {
			continue;
		}
		const double distance = fabs((double)index - target.position);
		const double alignment =
			fmax(0.0, 1.0 - distance / target.tolerance);
		const double amplitude =
			fmin(target.leading, (double)envelope[index]);
		strongest = fmax(strongest, alignment * amplitude);
	}
	return strongest;
}

bool bpma_tempo_interval_score(
	const float *envelope, size_t count, double lag, float *out_score) {
	if (envelope == NULL || out_score == NULL || count == 0 ||
		!isfinite(lag) || lag < 1.0 || lag >= (double)count ||
		!envelope_is_valid(envelope, count)) {
		return false;
	}

	const double tolerance =
		fmax(1.0, lag * BPMA_TEMPO_INTERVAL_TOLERANCE_RATIO);
	double matched = 0.0;
	double possible = 0.0;
	for (size_t index = 0; index < count; ++index) {
		if (!is_event(envelope, count, index)) {
			continue;
		}
		const double leading = (double)envelope[index];
		for (size_t multiple = 1;
			multiple <= BPMA_TEMPO_INTERVAL_MULTIPLE_COUNT;
			++multiple) {
			const double target =
				(double)index + lag * (double)multiple;
			if (target >= (double)count) {
				break;
			}
			const double weight =
				BPMA_TEMPO_INTERVAL_MULTIPLE_WEIGHTS[multiple -
								     1];
			possible += weight * leading;
			matched +=
				weight * event_match(envelope, count,
						 (struct event_target){
							 .position = target,
							 .tolerance = tolerance,
							 .leading = leading,
						 });
		}
	}
	if (!isfinite(matched) || !isfinite(possible)) {
		return false;
	}
	if (possible == 0.0) {
		*out_score = 0.0F;
		return true;
	}
	const double score = matched / possible;
	if (!isfinite(score) || score < 0.0 ||
		score > 1.0 + BPMA_TEMPO_INTERVAL_ROUNDOFF) {
		return false;
	}
	*out_score = (float)fmin(1.0, score);
	return true;
}
