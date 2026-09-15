#include "analysis/tempo.h"
#include "analysis/tempo_comb.h"
#include "analysis/tempo_correlation.h"
#include "analysis/tempo_fourier.h"
#include "analysis/tempo_grid.h"
#include "analysis/tempo_harmonic.h"
#include "analysis/tempo_interval.h"
#include "analysis/tempo_refine.h"
#include "analysis/tempo_tempogram.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

struct bpma_tempo {
	float *scores;
	struct bpma_tempo_candidate candidates[BPMA_TEMPO_MAX_CANDIDATES];
	double minimum_bpm;
	double maximum_bpm;
	size_t hop_size;
	size_t minimum_lag;
	size_t maximum_lag;
	size_t score_count;
	uint32_t sample_rate;
	size_t candidate_count;
	size_t selected_candidate_index;
	bool scored;
	enum bpma_tempo_periodicity_method periodicity_method;
	bpma_tempo_periodicity_score score;
};

struct tempo_rate {
	uint32_t sample_rate;
	size_t hop_size;
};

struct lag_bounds {
	size_t minimum;
	size_t maximum;
};

struct prepared_periodicity {
	bpma_tempo_prepared_score score;
	const void *context;
};

static bool score_grid_context(
	const void *context, double lag, float *out_score) {
	return bpma_tempo_grid_score_prepared(context, lag, out_score);
}

static bool score_tempogram_context(
	const void *context, double lag, float *out_score) {
	return bpma_tempo_tempogram_score_prepared(context, lag, out_score);
}

static bool score_joint_context(
	const void *context, double lag, float *out_score) {
	return bpma_tempo_joint_score_prepared(context, lag, out_score);
}

static long double bpm_to_lag_value(struct tempo_rate rate, double bpm) {
	const long double envelope_rate =
		(long double)rate.sample_rate / (long double)rate.hop_size;
	return 60.0L * envelope_rate / (long double)bpm;
}

static bool find_lag_bounds(
	const struct bpma_tempo_config *config, struct lag_bounds *out_bounds) {
	const struct tempo_rate rate = {
		.sample_rate = config->sample_rate,
		.hop_size = config->hop_size,
	};
	const long double minimum_value =
		bpm_to_lag_value(rate, config->maximum_bpm);
	const long double maximum_value =
		bpm_to_lag_value(rate, config->minimum_bpm);
	if (!isfinite(minimum_value) || !isfinite(maximum_value) ||
		minimum_value > (long double)SIZE_MAX ||
		maximum_value > (long double)SIZE_MAX) {
		return false;
	}

	const long double minimum_lag = ceill(minimum_value);
	const long double maximum_lag = floorl(maximum_value);
	if (minimum_lag < 1.0L || maximum_lag < minimum_lag) {
		return false;
	}

	out_bounds->minimum = (size_t)minimum_lag;
	out_bounds->maximum = (size_t)maximum_lag;
	return true;
}

enum bpma_tempo_status bpma_tempo_create(
	const struct bpma_tempo_config *config, struct bpma_tempo **out_tempo) {
	if (config == NULL || out_tempo == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	*out_tempo = NULL;
	if (config->sample_rate == 0 || config->hop_size == 0 ||
		!isfinite(config->minimum_bpm) ||
		!isfinite(config->maximum_bpm) || config->minimum_bpm <= 0.0 ||
		config->maximum_bpm <= config->minimum_bpm ||
		(config->periodicity_method != BPMA_TEMPO_AUTOCORRELATION &&
			config->periodicity_method != BPMA_TEMPO_FOURIER &&
			config->periodicity_method !=
				BPMA_TEMPO_ONSET_INTERVAL &&
			config->periodicity_method != BPMA_TEMPO_BEAT_GRID &&
			config->periodicity_method != BPMA_TEMPO_COMB_FILTER &&
			config->periodicity_method !=
				BPMA_TEMPO_FOURIER_TEMPOGRAM &&
			config->periodicity_method !=
				BPMA_TEMPO_CORRELATION_TEMPOGRAM)) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}

	struct lag_bounds bounds = {0};
	if (!find_lag_bounds(config, &bounds)) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	const size_t score_count = bounds.maximum - bounds.minimum + 1;
	if (score_count > SIZE_MAX / sizeof(float)) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}

	struct bpma_tempo *tempo = calloc(1, sizeof(*tempo));
	if (tempo == NULL) {
		return BPMA_TEMPO_OUT_OF_MEMORY;
	}
	tempo->scores = calloc(score_count, sizeof(*tempo->scores));
	if (tempo->scores == NULL) {
		free(tempo);
		return BPMA_TEMPO_OUT_OF_MEMORY;
	}

	tempo->minimum_bpm = config->minimum_bpm;
	tempo->maximum_bpm = config->maximum_bpm;
	tempo->hop_size = config->hop_size;
	tempo->minimum_lag = bounds.minimum;
	tempo->maximum_lag = bounds.maximum;
	tempo->score_count = score_count;
	tempo->sample_rate = config->sample_rate;
	tempo->periodicity_method = config->periodicity_method;
	if (config->periodicity_method == BPMA_TEMPO_FOURIER) {
		tempo->score = bpma_tempo_fourier_score;
	} else if (config->periodicity_method == BPMA_TEMPO_ONSET_INTERVAL) {
		tempo->score = bpma_tempo_interval_score;
	} else if (config->periodicity_method == BPMA_TEMPO_BEAT_GRID) {
		tempo->score = bpma_tempo_grid_score;
	} else if (config->periodicity_method == BPMA_TEMPO_COMB_FILTER) {
		tempo->score = bpma_tempo_comb_score;
	} else if (config->periodicity_method == BPMA_TEMPO_FOURIER_TEMPOGRAM ||
		   config->periodicity_method ==
			   BPMA_TEMPO_CORRELATION_TEMPOGRAM) {
		tempo->score = NULL;
	} else {
		tempo->score = bpma_tempo_correlation;
	}
	*out_tempo = tempo;
	return BPMA_TEMPO_OK;
}

bool bpma_tempo_grid(
	const struct bpma_tempo *tempo, struct bpma_tempo_grid *out_grid) {
	if (tempo == NULL || out_grid == NULL) {
		return false;
	}
	*out_grid = (struct bpma_tempo_grid){
		.envelope_rate_numerator = tempo->sample_rate,
		.envelope_rate_denominator = tempo->hop_size,
		.minimum_lag = tempo->minimum_lag,
		.maximum_lag = tempo->maximum_lag,
	};
	return true;
}

enum bpma_tempo_status bpma_tempo_bpm_to_lag(
	const struct bpma_tempo *tempo, double bpm, double *out_lag) {
	if (tempo == NULL || out_lag == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	if (!isfinite(bpm) || bpm < tempo->minimum_bpm ||
		bpm > tempo->maximum_bpm) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}

	const struct tempo_rate rate = {
		.sample_rate = tempo->sample_rate,
		.hop_size = tempo->hop_size,
	};
	const long double lag = bpm_to_lag_value(rate, bpm);
	if (!isfinite(lag) || lag <= 0.0L || lag > (long double)DBL_MAX) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	*out_lag = (double)lag;
	return BPMA_TEMPO_OK;
}

enum bpma_tempo_status bpma_tempo_lag_to_bpm(
	const struct bpma_tempo *tempo, double lag, double *out_bpm) {
	if (tempo == NULL || out_bpm == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	if (!isfinite(lag) || lag <= 0.0) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}

	const long double bpm =
		60.0L * (long double)tempo->sample_rate /
		((long double)tempo->hop_size * (long double)lag);
	if (!isfinite(bpm) || bpm < (long double)tempo->minimum_bpm ||
		bpm > (long double)tempo->maximum_bpm) {
		return BPMA_TEMPO_UNSUPPORTED_CONFIGURATION;
	}
	*out_bpm = (double)bpm;
	return BPMA_TEMPO_OK;
}

static bool envelope_is_valid(const float *envelope, size_t count) {
	for (size_t index = 0; index < count; ++index) {
		if (!isfinite(envelope[index]) || envelope[index] < 0.0F) {
			return false;
		}
	}
	return true;
}

static bool is_local_maximum(const float *scores, size_t count, size_t index) {
	if (scores[index] <= 0.0F) {
		return false;
	}
	if (count == 1) {
		return true;
	}
	if (index == 0) {
		return scores[index] > scores[index + 1];
	}
	if (index + 1 == count) {
		return scores[index] > scores[index - 1];
	}
	return scores[index] > scores[index - 1] &&
	       scores[index] > scores[index + 1];
}

static bool candidate_precedes(const struct bpma_tempo_candidate *candidate,
	const struct bpma_tempo_candidate *other) {
	return candidate->score > other->score ||
	       (candidate->score == other->score &&
		       candidate->lag < other->lag);
}

static void insert_candidate(struct bpma_tempo *tempo,
	const struct bpma_tempo_candidate *candidate) {
	size_t position = 0;
	while (position < tempo->candidate_count &&
		!candidate_precedes(candidate, &tempo->candidates[position])) {
		++position;
	}
	if (position >= BPMA_TEMPO_MAX_CANDIDATES) {
		return;
	}

	if (tempo->candidate_count < BPMA_TEMPO_MAX_CANDIDATES) {
		++tempo->candidate_count;
	}
	for (size_t index = tempo->candidate_count - 1; index > position;
		--index) {
		tempo->candidates[index] = tempo->candidates[index - 1];
	}
	tempo->candidates[position] = *candidate;
}

static bool extract_candidates(struct bpma_tempo *tempo, const float *envelope,
	size_t envelope_count, struct prepared_periodicity prepared) {
	tempo->candidate_count = 0;
	const struct bpma_tempo_refine_config refine_config = {
		.envelope = envelope,
		.scores = tempo->scores,
		.envelope_count = envelope_count,
		.first_lag = tempo->minimum_lag,
		.score_count = tempo->score_count,
		.hop_size = tempo->hop_size,
		.sample_rate = tempo->sample_rate,
		.minimum_bpm = tempo->minimum_bpm,
		.maximum_bpm = tempo->maximum_bpm,
		.score = tempo->score,
		.prepared_score = prepared.score,
		.score_context = prepared.context,
	};
	for (size_t index = 0; index < tempo->score_count; ++index) {
		if (!is_local_maximum(
			    tempo->scores, tempo->score_count, index)) {
			continue;
		}

		const size_t lag = tempo->minimum_lag + index;
		double refined_lag = 0.0;
		float refined_score = 0.0F;
		double bpm = 0.0;
		if (!bpma_tempo_refine_lag(
			    &refine_config, index, &refined_lag)) {
			return false;
		}
		const bool refined_scored =
			prepared.score != NULL
				? prepared.score(prepared.context, refined_lag,
					  &refined_score)
				: tempo->score(envelope, envelope_count,
					  refined_lag, &refined_score);
		if (!refined_scored ||
			bpma_tempo_lag_to_bpm(tempo, refined_lag, &bpm) !=
				BPMA_TEMPO_OK ||
			!isfinite(bpm)) {
			return false;
		}
		float adjacent_score = 0.0F;
		if (index > 0) {
			adjacent_score =
				fmaxf(adjacent_score, tempo->scores[index - 1]);
		}
		if (index + 1 < tempo->score_count) {
			adjacent_score =
				fmaxf(adjacent_score, tempo->scores[index + 1]);
		}
		const struct bpma_tempo_candidate candidate = {
			.score = tempo->scores[index],
			.refined_score = refined_score,
			.prominence = tempo->scores[index] - adjacent_score,
			.lag = lag,
			.refined_lag = refined_lag,
			.bpm = bpm,
		};
		insert_candidate(tempo, &candidate);
	}
	return true;
}

enum bpma_tempo_status bpma_tempo_score(struct bpma_tempo *tempo,
	const float *conditioned_envelope, size_t envelope_count) {
	if (tempo == NULL || conditioned_envelope == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	tempo->scored = false;
	tempo->candidate_count = 0;
	if (envelope_count <= tempo->maximum_lag ||
		envelope_count - tempo->maximum_lag < 2) {
		return BPMA_TEMPO_INSUFFICIENT_DATA;
	}
	if (!envelope_is_valid(conditioned_envelope, envelope_count)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	struct bpma_tempo_grid_context grid_context = {0};
	struct bpma_tempo_tempogram_context tempogram_context = {0};
	struct prepared_periodicity prepared = {0};
	if (tempo->periodicity_method == BPMA_TEMPO_BEAT_GRID &&
		!bpma_tempo_grid_prepare(
			conditioned_envelope, envelope_count, &grid_context)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	if (tempo->periodicity_method == BPMA_TEMPO_BEAT_GRID) {
		prepared = (struct prepared_periodicity){
			.score = score_grid_context,
			.context = &grid_context,
		};
	} else if (tempo->periodicity_method == BPMA_TEMPO_FOURIER_TEMPOGRAM ||
		   tempo->periodicity_method ==
			   BPMA_TEMPO_CORRELATION_TEMPOGRAM) {
		if (!bpma_tempo_tempogram_prepare(conditioned_envelope,
			    envelope_count,
			    &(const struct bpma_tempo_tempogram_config){
				    .sample_rate = tempo->sample_rate,
				    .hop_size = tempo->hop_size,
			    },
			    &tempogram_context)) {
			return BPMA_TEMPO_INVALID_DATA;
		}
		prepared = (struct prepared_periodicity){
			.score = tempo->periodicity_method ==
						 BPMA_TEMPO_FOURIER_TEMPOGRAM
					 ? score_tempogram_context
					 : score_joint_context,
			.context = &tempogram_context,
		};
	}

	for (size_t index = 0; index < tempo->score_count; ++index) {
		const size_t lag = tempo->minimum_lag + index;
		const bool scored =
			prepared.score != NULL
				? prepared.score(prepared.context, (double)lag,
					  &tempo->scores[index])
				: tempo->score(conditioned_envelope,
					  envelope_count, (double)lag,
					  &tempo->scores[index]);
		if (!scored) {
			return BPMA_TEMPO_INVALID_DATA;
		}
	}
	if (!extract_candidates(
		    tempo, conditioned_envelope, envelope_count, prepared)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	if (!bpma_tempo_rank_harmonics(tempo->scores, tempo->minimum_lag,
		    tempo->score_count, tempo->candidates,
		    tempo->candidate_count,
		    tempo->periodicity_method != BPMA_TEMPO_AUTOCORRELATION,
		    &tempo->selected_candidate_index)) {
		return BPMA_TEMPO_INVALID_DATA;
	}
	tempo->scored = true;
	return BPMA_TEMPO_OK;
}

const float *bpma_tempo_periodicity(const struct bpma_tempo *tempo,
	size_t *out_first_lag, size_t *out_count) {
	if (out_first_lag == NULL || out_count == NULL) {
		return NULL;
	}
	if (tempo == NULL || !tempo->scored) {
		*out_first_lag = 0;
		*out_count = 0;
		return NULL;
	}
	*out_first_lag = tempo->minimum_lag;
	*out_count = tempo->score_count;
	return tempo->scores;
}

const struct bpma_tempo_candidate *bpma_tempo_candidates(
	const struct bpma_tempo *tempo, size_t *out_count) {
	if (out_count == NULL) {
		return NULL;
	}
	if (tempo == NULL || !tempo->scored || tempo->candidate_count == 0) {
		*out_count = 0;
		return NULL;
	}
	*out_count = tempo->candidate_count;
	return tempo->candidates;
}

const struct bpma_tempo_candidate *bpma_tempo_selected_candidate(
	const struct bpma_tempo *tempo) {
	if (tempo == NULL || !tempo->scored || tempo->candidate_count == 0) {
		return NULL;
	}
	return &tempo->candidates[tempo->selected_candidate_index];
}

void bpma_tempo_destroy(struct bpma_tempo *tempo) {
	if (tempo == NULL) {
		return;
	}
	free(tempo->scores);
	free(tempo);
}
