#include "analysis/tempo_correlation.h"

#include <float.h>
#include <math.h>

static const double BPMA_TEMPO_CORRELATION_ROUNDOFF = 64.0 * DBL_EPSILON;

static size_t correlation_overlap(
	size_t count, size_t lower_lag, double fraction) {
	return count - lower_lag - (fraction > 0.0 ? 1 : 0);
}

bool bpma_tempo_correlation(
	const float *envelope, size_t count, double lag, float *out_score) {
	if (envelope == NULL || out_score == NULL || !isfinite(lag) ||
		lag < 1.0 || lag >= (double)count) {
		return false;
	}
	const double lower_value = floor(lag);
	const size_t lower_lag = (size_t)lower_value;
	const double fraction = lag - lower_value;
	const size_t overlap = correlation_overlap(count, lower_lag, fraction);
	if (overlap < 2) {
		return false;
	}

	double leading_mean = 0.0;
	double trailing_mean = 0.0;
	double covariance = 0.0;
	double leading_variance = 0.0;
	double trailing_variance = 0.0;
	for (size_t index = 0; index < overlap; ++index) {
		const double leading = (double)envelope[index];
		const double lower = (double)envelope[index + lower_lag];
		double trailing = lower;
		if (fraction > 0.0) {
			const double upper =
				(double)envelope[index + lower_lag + 1];
			trailing += fraction * (upper - lower);
		}

		const double sample_count = (double)(index + 1);
		const double leading_delta = leading - leading_mean;
		const double trailing_delta = trailing - trailing_mean;
		leading_mean += leading_delta / sample_count;
		trailing_mean += trailing_delta / sample_count;
		covariance += leading_delta * (trailing - trailing_mean);
		leading_variance += leading_delta * (leading - leading_mean);
		trailing_variance +=
			trailing_delta * (trailing - trailing_mean);
	}

	if (leading_variance <= 0.0 || trailing_variance <= 0.0) {
		*out_score = 0.0F;
		return true;
	}
	const double denominator =
		sqrt(leading_variance) * sqrt(trailing_variance);
	const double score = covariance / denominator;
	if (!isfinite(score) ||
		score < -1.0 - BPMA_TEMPO_CORRELATION_ROUNDOFF ||
		score > 1.0 + BPMA_TEMPO_CORRELATION_ROUNDOFF) {
		return false;
	}
	*out_score = (float)fmax(-1.0, fmin(1.0, score));
	return true;
}
