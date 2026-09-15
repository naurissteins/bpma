#include "analysis/tempo_comb.h"

#include <float.h>
#include <math.h>

enum {
	BPMA_TEMPO_COMB_TAP_COUNT = 4,
};

static const double BPMA_TEMPO_COMB_DECAY = 0.75;
static const double BPMA_TEMPO_COMB_WEIGHT_SUM = 2.734375;
static const double BPMA_TEMPO_COMB_ROUNDOFF = 128.0 * DBL_EPSILON;

struct bpma_comb_sample {
	size_t count;
	double position;
};

struct bpma_comb_response {
	size_t count;
	size_t index;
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

static double interpolate(
	const float *envelope, const struct bpma_comb_sample *sample) {
	const double lower_value = floor(sample->position);
	const size_t lower = (size_t)lower_value;
	if (lower + 1 >= sample->count) {
		return (double)envelope[lower];
	}
	const double fraction = sample->position - lower_value;
	return (1.0 - fraction) * (double)envelope[lower] +
	       fraction * (double)envelope[lower + 1];
}

static double comb_response(
	const float *envelope, const struct bpma_comb_response *config) {
	double response = (double)envelope[config->index];
	double weight = 1.0;
	for (size_t tap = 1; tap < BPMA_TEMPO_COMB_TAP_COUNT; ++tap) {
		const double position =
			(double)config->index - (double)tap * config->lag;
		if (position < 0.0) {
			break;
		}
		weight *= BPMA_TEMPO_COMB_DECAY;
		const struct bpma_comb_sample sample = {
			.count = config->count,
			.position = position,
		};
		response += weight * interpolate(envelope, &sample);
	}
	return response / BPMA_TEMPO_COMB_WEIGHT_SUM;
}

bool bpma_tempo_comb_score(
	const float *envelope, size_t count, double lag, float *out_score) {
	if (envelope == NULL || out_score == NULL || count == 0 ||
		!isfinite(lag) || lag < 1.0 || lag >= (double)count ||
		!envelope_is_valid(envelope, count)) {
		return false;
	}

	double input_energy = 0.0;
	double output_energy = 0.0;
	for (size_t index = 0; index < count; ++index) {
		const double input = (double)envelope[index];
		const struct bpma_comb_response response = {
			.count = count,
			.index = index,
			.lag = lag,
		};
		const double output = comb_response(envelope, &response);
		input_energy += input * input;
		output_energy += output * output;
	}
	if (!isfinite(input_energy) || !isfinite(output_energy)) {
		return false;
	}
	if (input_energy == 0.0) {
		*out_score = 0.0F;
		return true;
	}

	const double score = sqrt(output_energy / input_energy);
	if (!isfinite(score) || score < 0.0 ||
		score > 1.0 + BPMA_TEMPO_COMB_ROUNDOFF) {
		return false;
	}
	*out_score = (float)fmin(1.0, score);
	return true;
}
