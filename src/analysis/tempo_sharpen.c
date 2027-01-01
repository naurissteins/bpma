#include "analysis/tempo_sharpen.h"

#include "analysis/tempo.h"
#include "analysis/tempo_correlation.h"

#include <math.h>

enum {
	BPMA_TEMPO_SHARPEN_MAXIMUM_BEATS = 16,
	BPMA_TEMPO_SHARPEN_POINTS = 5,
};

static const double BPMA_TEMPO_SHARPEN_MAXIMUM_CHANGE = 0.01;
static const float BPMA_TEMPO_SHARPEN_MINIMUM_SCORE = 0.30F;

struct envelope_view {
	const float *values;
	size_t count;
};

// Finds a clear correlation peak within two hops of the expected lag
static bool find_peak(const struct envelope_view *envelope, double expected_lag,
	double *out_lag) {
	const double first_lag = round(expected_lag) - 2.0;
	if (first_lag < 1.0 ||
		first_lag + 4.0 > (double)envelope->count / 2.0) {
		return false;
	}
	float scores[BPMA_TEMPO_SHARPEN_POINTS] = {0};
	size_t best = 0;
	for (size_t index = 0; index < BPMA_TEMPO_SHARPEN_POINTS; ++index) {
		if (!bpma_tempo_correlation(envelope->values, envelope->count,
			    first_lag + (double)index, &scores[index])) {
			return false;
		}
		if (scores[index] > scores[best]) {
			best = index;
		}
	}
	if (best == 0 || best + 1 == BPMA_TEMPO_SHARPEN_POINTS ||
		scores[best] < BPMA_TEMPO_SHARPEN_MINIMUM_SCORE) {
		return false;
	}
	const double left = (double)scores[best - 1];
	const double center = (double)scores[best];
	const double right = (double)scores[best + 1];
	const double curvature = left - 2.0 * center + right;
	if (!isfinite(curvature) || curvature >= 0.0) {
		return false;
	}
	*out_lag = first_lag + (double)best + 0.5 * (left - right) / curvature;
	return isfinite(*out_lag);
}

void bpma_tempo_sharpen(const struct bpma_condition_config *config,
	const float *envelope, size_t count, struct bpm_result *result) {
	if (!result->valid) {
		return;
	}
	const double hops_per_minute =
		60.0 * (double)config->sample_rate / (double)config->hop_size;
	const struct envelope_view view = {.values = envelope, .count = count};
	double beat_lag = hops_per_minute / result->bpm;
	for (int beats = 1; beats <= BPMA_TEMPO_SHARPEN_MAXIMUM_BEATS;
		beats *= 2) {
		double lag = 0.0;
		if (!find_peak(&view, beat_lag * (double)beats, &lag)) {
			break;
		}
		beat_lag = lag / (double)beats;
	}
	const double bpm = hops_per_minute / beat_lag;
	if (isfinite(bpm) && bpm >= (double)BPMA_TEMPO_DEFAULT_MINIMUM_BPM &&
		bpm <= (double)BPMA_TEMPO_DEFAULT_MAXIMUM_BPM &&
		fabs(bpm - result->bpm) <=
			BPMA_TEMPO_SHARPEN_MAXIMUM_CHANGE * result->bpm) {
		result->bpm = bpm;
	}
}
