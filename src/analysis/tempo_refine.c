#include "analysis/tempo_refine.h"

#include <float.h>
#include <math.h>
#include <stdint.h>

static const double BPMA_TEMPO_INTERPOLATION_ROUNDOFF = 64.0 * DBL_EPSILON;

struct vertex_points {
	double left;
	double center;
	double right;
	double fallback_lag;
	size_t center_lag;
};

static double bpm_to_lag(
	const struct bpma_tempo_refine_config *config, double bpm) {
	return 60.0 * (double)config->sample_rate /
	       ((double)config->hop_size * bpm);
}

static double refine_vertex(const struct bpma_tempo_refine_config *config,
	struct vertex_points points) {
	const double curvature =
		points.left - 2.0 * points.center + points.right;
	const double scale = fmax(
		1.0, fmax(fabs(points.left),
			     fmax(fabs(points.center), fabs(points.right))));
	if (!isfinite(curvature) ||
		fabs(curvature) <= BPMA_TEMPO_INTERPOLATION_ROUNDOFF * scale) {
		return points.fallback_lag;
	}

	const double offset = 0.5 * (points.left - points.right) / curvature;
	const double refined = (double)points.center_lag + offset;
	if (!isfinite(offset) || fabs(offset) > 0.5 || !isfinite(refined)) {
		return points.fallback_lag;
	}
	const double minimum_lag = bpm_to_lag(config, config->maximum_bpm);
	const double maximum_lag = bpm_to_lag(config, config->minimum_bpm);
	return fmax(minimum_lag, fmin(maximum_lag, refined));
}

static bool guard_score(const struct bpma_tempo_refine_config *config,
	size_t lag, float *out_score) {
	if (lag == 0 || config->envelope_count <= lag ||
		config->envelope_count - lag < 2) {
		return false;
	}
	return config->prepared_score != NULL
		       ? config->prepared_score(
				 config->score_context, (double)lag, out_score)
		       : config->score(config->envelope, config->envelope_count,
				 (double)lag, out_score);
}

static double refine_minimum_lag(
	const struct bpma_tempo_refine_config *config) {
	const size_t lag = config->first_lag;
	if (config->score_count < 2 || lag < 2) {
		return (double)lag;
	}

	float guard = 0.0F;
	if (!guard_score(config, lag - 1, &guard)) {
		return (double)lag;
	}
	const double center = (double)config->scores[0];
	if (lag >= 3) {
		float outer_guard = 0.0F;
		if (guard_score(config, lag - 2, &outer_guard) &&
			guard > outer_guard && (double)guard > center) {
			return refine_vertex(
				config, (struct vertex_points){
						.left = (double)outer_guard,
						.center = (double)guard,
						.right = center,
						.fallback_lag = (double)lag,
						.center_lag = lag - 1,
					});
		}
	}
	return refine_vertex(config, (struct vertex_points){
					     .left = (double)guard,
					     .center = center,
					     .right = (double)config->scores[1],
					     .fallback_lag = (double)lag,
					     .center_lag = lag,
				     });
}

static double refine_maximum_lag(
	const struct bpma_tempo_refine_config *config) {
	const size_t lag = config->first_lag + config->score_count - 1;
	if (config->score_count < 2 || lag > SIZE_MAX - 2) {
		return (double)lag;
	}

	float guard = 0.0F;
	if (!guard_score(config, lag + 1, &guard)) {
		return (double)lag;
	}
	const double center = (double)config->scores[config->score_count - 1];
	float outer_guard = 0.0F;
	if (guard_score(config, lag + 2, &outer_guard) && guard > outer_guard &&
		(double)guard > center) {
		return refine_vertex(
			config, (struct vertex_points){
					.left = center,
					.center = (double)guard,
					.right = (double)outer_guard,
					.fallback_lag = (double)lag,
					.center_lag = lag + 1,
				});
	}
	return refine_vertex(config,
		(struct vertex_points){
			.left = (double)config->scores[config->score_count - 2],
			.center = center,
			.right = (double)guard,
			.fallback_lag = (double)lag,
			.center_lag = lag,
		});
}

static bool config_is_valid(const struct bpma_tempo_refine_config *config,
	size_t score_index, const double *out_lag) {
	return config != NULL && out_lag != NULL && config->envelope != NULL &&
	       config->scores != NULL && config->envelope_count > 0 &&
	       config->first_lag > 0 && config->score_count > 0 &&
	       config->first_lag <= SIZE_MAX - (config->score_count - 1) &&
	       config->hop_size > 0 && config->sample_rate > 0 &&
	       isfinite(config->minimum_bpm) && isfinite(config->maximum_bpm) &&
	       config->minimum_bpm > 0.0 &&
	       config->maximum_bpm > config->minimum_bpm &&
	       (config->score != NULL ||
		       (config->prepared_score != NULL &&
			       config->score_context != NULL)) &&
	       score_index < config->score_count;
}

bool bpma_tempo_refine_lag(const struct bpma_tempo_refine_config *config,
	size_t score_index, double *out_lag) {
	if (!config_is_valid(config, score_index, out_lag)) {
		return false;
	}
	if (score_index == 0) {
		*out_lag = refine_minimum_lag(config);
	} else if (score_index + 1 == config->score_count) {
		*out_lag = refine_maximum_lag(config);
	} else {
		const size_t lag = config->first_lag + score_index;
		*out_lag = refine_vertex(config,
			(struct vertex_points){
				.left = (double)config->scores[score_index - 1],
				.center = (double)config->scores[score_index],
				.right =
					(double)config->scores[score_index + 1],
				.fallback_lag = (double)lag,
				.center_lag = lag,
			});
	}
	return isfinite(*out_lag);
}
