#include "analysis/tempo_harmonic.h"

#include <float.h>
#include <math.h>
#include <stdint.h>

static const double BPMA_TEMPO_HARMONIC_ROUNDOFF = 64.0 * DBL_EPSILON;
static const double BPMA_TEMPO_RELATION_TOLERANCE = 0.03;
static const double BPMA_TEMPO_PRIOR_CENTER_BPM = 110.0;
static const double BPMA_TEMPO_PRIOR_SPREAD_OCTAVES = 0.9;
static const double BPMA_TEMPO_PRIOR_MINIMUM_WINNER_BPM = 180.0;
static const float BPMA_TEMPO_PRIOR_MAXIMUM_HARMONIC_STRENGTH = 0.60F;
static const double BPMA_TEMPO_FUNDAMENTAL_WEIGHT = 0.65;
static const double BPMA_TEMPO_SECOND_PERIOD_WEIGHT = 0.20;
static const double BPMA_TEMPO_THIRD_PERIOD_WEIGHT = 0.10;
static const double BPMA_TEMPO_SUBDIVISION_WEIGHT = 0.05;

struct score_grid {
	const float *scores;
	size_t first_lag;
	size_t count;
};

struct evidence_target {
	double lag;
	double weight;
};

enum bpma_tempo_relation bpma_tempo_classify_relation(
	double reference_bpm, double candidate_bpm) {
	if (!isfinite(reference_bpm) || !isfinite(candidate_bpm) ||
		reference_bpm <= 0.0 || candidate_bpm <= 0.0) {
		return BPMA_TEMPO_UNRELATED;
	}

	const double ratio = candidate_bpm / reference_bpm;
	static const struct {
		double ratio;
		enum bpma_tempo_relation relation;
	} relations[] = {
		{0.5, BPMA_TEMPO_HALF_TIME},
		{1.0, BPMA_TEMPO_SAME_TIME},
		{2.0, BPMA_TEMPO_DOUBLE_TIME},
	};
	for (size_t index = 0; index < sizeof(relations) / sizeof(relations[0]);
		++index) {
		const double tolerance =
			relations[index].ratio * BPMA_TEMPO_RELATION_TOLERANCE;
		if (fabs(ratio - relations[index].ratio) <= tolerance) {
			return relations[index].relation;
		}
	}
	return BPMA_TEMPO_UNRELATED;
}

static bool score_at_lag(
	const struct score_grid *grid, double lag, double *out_score) {
	const size_t last_lag = grid->first_lag + grid->count - 1;
	if (!isfinite(lag) || lag < (double)grid->first_lag - 0.5 ||
		lag > (double)last_lag + 0.5) {
		return false;
	}
	lag = fmax((double)grid->first_lag, fmin((double)last_lag, lag));

	const double lower_value = floor(lag);
	const size_t lower_lag = (size_t)lower_value;
	const size_t lower_index = lower_lag - grid->first_lag;
	double score = (double)grid->scores[lower_index];
	if (lower_lag < last_lag) {
		const double fraction = lag - lower_value;
		score += fraction *
			 ((double)grid->scores[lower_index + 1] - score);
	}
	if (!isfinite(score)) {
		return false;
	}
	*out_score = fmax(0.0, score);
	return true;
}

static bool add_evidence(const struct score_grid *grid,
	struct evidence_target target, double *weighted_score) {
	double score = 0.0;
	if (!score_at_lag(grid, target.lag, &score)) {
		return true;
	}
	*weighted_score += target.weight * score;
	return isfinite(*weighted_score);
}

static bool score_candidate(
	const struct score_grid *grid, struct bpma_tempo_candidate *candidate) {
	if (!isfinite(candidate->score) || candidate->score <= 0.0F ||
		!isfinite(candidate->refined_score) ||
		candidate->refined_score < -1.0F ||
		candidate->refined_score > 1.0F ||
		candidate->lag < grid->first_lag ||
		candidate->lag - grid->first_lag >= grid->count ||
		!isfinite(candidate->refined_lag) ||
		candidate->refined_lag < (double)grid->first_lag - 1.0 ||
		candidate->refined_lag >
			(double)(grid->first_lag + grid->count) ||
		!isfinite(candidate->bpm) || candidate->bpm <= 0.0) {
		return false;
	}

	double weighted_score = BPMA_TEMPO_FUNDAMENTAL_WEIGHT *
				fmax(0.0, (double)candidate->refined_score);
	const struct evidence_target second_period = {
		.lag = candidate->refined_lag * 2.0,
		.weight = BPMA_TEMPO_SECOND_PERIOD_WEIGHT,
	};
	const struct evidence_target third_period = {
		.lag = candidate->refined_lag * 3.0,
		.weight = BPMA_TEMPO_THIRD_PERIOD_WEIGHT,
	};
	const struct evidence_target subdivision = {
		.lag = candidate->refined_lag * 0.5,
		.weight = BPMA_TEMPO_SUBDIVISION_WEIGHT,
	};
	if (!add_evidence(grid, second_period, &weighted_score) ||
		!add_evidence(grid, third_period, &weighted_score) ||
		!add_evidence(grid, subdivision, &weighted_score)) {
		return false;
	}

	if (!isfinite(weighted_score) || weighted_score < 0.0 ||
		weighted_score > 1.0 + BPMA_TEMPO_HARMONIC_ROUNDOFF) {
		return false;
	}
	candidate->harmonic_score = (float)fmin(1.0, weighted_score);
	return true;
}

static bool candidate_precedes(const struct bpma_tempo_candidate *candidate,
	const struct bpma_tempo_candidate *other, bool use_prior) {
	if (!use_prior) {
		return candidate->harmonic_score > other->harmonic_score ||
		       (candidate->harmonic_score == other->harmonic_score &&
			       (candidate->score > other->score ||
				       (candidate->score == other->score &&
					       candidate->lag < other->lag)));
	}
	const double candidate_distance =
		log2(candidate->bpm / BPMA_TEMPO_PRIOR_CENTER_BPM) /
		BPMA_TEMPO_PRIOR_SPREAD_OCTAVES;
	const double other_distance =
		log2(other->bpm / BPMA_TEMPO_PRIOR_CENTER_BPM) /
		BPMA_TEMPO_PRIOR_SPREAD_OCTAVES;
	const double candidate_score =
		(double)candidate->harmonic_score *
		exp(-0.5 * candidate_distance * candidate_distance);
	const double other_score = (double)other->harmonic_score *
				   exp(-0.5 * other_distance * other_distance);
	return candidate_score > other_score ||
	       (candidate_score == other_score &&
		       (candidate->score > other->score ||
			       (candidate->score == other->score &&
				       candidate->lag < other->lag)));
}

bool bpma_tempo_rank_harmonics(const float *scores, size_t first_lag,
	size_t score_count, struct bpma_tempo_candidate *candidates,
	size_t candidate_count, bool prefer_prior, size_t *out_selected_index) {
	if (scores == NULL || score_count == 0 || first_lag == 0 ||
		first_lag > SIZE_MAX - (score_count - 1) ||
		candidates == NULL ||
		candidate_count > BPMA_TEMPO_MAX_CANDIDATES ||
		out_selected_index == NULL) {
		return false;
	}
	*out_selected_index = 0;
	if (candidate_count == 0) {
		return true;
	}

	const struct score_grid grid = {
		.scores = scores,
		.first_lag = first_lag,
		.count = score_count,
	};
	float strongest_harmonic = 0.0F;
	for (size_t index = 0; index < candidate_count; ++index) {
		if (!score_candidate(&grid, &candidates[index])) {
			return false;
		}
		strongest_harmonic = fmaxf(
			strongest_harmonic, candidates[index].harmonic_score);
	}
	for (size_t index = 1; index < candidate_count; ++index) {
		if (candidate_precedes(&candidates[index],
			    &candidates[*out_selected_index], false)) {
			*out_selected_index = index;
		}
	}
	const bool use_prior =
		prefer_prior ||
		(strongest_harmonic <
				BPMA_TEMPO_PRIOR_MAXIMUM_HARMONIC_STRENGTH &&
			candidates[*out_selected_index].bpm >=
				BPMA_TEMPO_PRIOR_MINIMUM_WINNER_BPM);
	if (use_prior) {
		*out_selected_index = 0;
		for (size_t index = 1; index < candidate_count; ++index) {
			if (candidate_precedes(&candidates[index],
				    &candidates[*out_selected_index], true)) {
				*out_selected_index = index;
			}
		}
	}

	const double selected_bpm = candidates[*out_selected_index].bpm;
	for (size_t index = 0; index < candidate_count; ++index) {
		candidates[index].relation_to_selected =
			bpma_tempo_classify_relation(
				selected_bpm, candidates[index].bpm);
	}
	return true;
}
