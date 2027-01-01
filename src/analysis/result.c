#include "analysis/result.h"

#include <math.h>

enum {
	BPMA_RESULT_MINIMUM_DURATION_SECONDS = 8,
	BPMA_RESULT_MINIMUM_ACTIVE_ONSETS = 4,
	BPMA_RESULT_TARGET_DURATION_SECONDS = 24,
	BPMA_RESULT_TARGET_ACTIVE_ONSETS = 16,
	BPMA_RESULT_MINIMUM_ACTIVITY_SPAN_SECONDS = 4,
};

static const double BPMA_RESULT_PEAK_PROMINENCE_WEIGHT = 0.05;
static const double BPMA_RESULT_CANDIDATE_SEPARATION_WEIGHT = 0.05;
static const double BPMA_RESULT_HARMONIC_STRENGTH_WEIGHT = 0.30;
static const double BPMA_RESULT_REGIONAL_AGREEMENT_WEIGHT = 0.35;
static const double BPMA_RESULT_DURATION_WEIGHT = 0.10;
static const double BPMA_RESULT_ACTIVITY_WEIGHT = 0.15;
static const double BPMA_RESULT_ACTIVITY_COUNT_WEIGHT = 0.50;
static const double BPMA_RESULT_ACTIVITY_SPAN_WEIGHT = 0.50;
static const float BPMA_RESULT_MINIMUM_HARMONIC_STRENGTH = 0.30F;
static const float BPMA_RESULT_MINIMUM_REGIONAL_AGREEMENT = 0.65F;
static const float BPMA_RESULT_MINIMUM_CONFIDENCE = 0.60F;
static const double BPMA_RESULT_MINIMUM_NORMALIZATION_RMS = 1.0e-6;
static const double BPMA_RESULT_STEPS_PER_BPM = 10.0;

static bool signal_quality_is_valid(const struct bpma_signal_quality *quality) {
	return isfinite(quality->analyzed_duration_seconds) &&
	       quality->analyzed_duration_seconds >= 0.0 &&
	       isfinite(quality->activity_span_seconds) &&
	       quality->activity_span_seconds >= 0.0 &&
	       quality->activity_span_seconds <=
		       quality->analyzed_duration_seconds &&
	       isfinite(quality->normalization_rms) &&
	       quality->normalization_rms >= 0.0;
}

static bool unit_score_is_valid(float score) {
	return isfinite(score) && score >= 0.0F && score <= 1.0F;
}

static bool consensus_is_valid(
	const struct bpma_tempo_consensus_result *consensus) {
	if (!isfinite(consensus->bpm) ||
		!unit_score_is_valid(consensus->agreement) ||
		!unit_score_is_valid(consensus->peak_prominence) ||
		!unit_score_is_valid(consensus->candidate_separation) ||
		!unit_score_is_valid(consensus->harmonic_strength) ||
		consensus->usable_region_count > consensus->region_count ||
		consensus->contributing_region_count >
			consensus->usable_region_count ||
		consensus->agreeing_region_count >
			consensus->contributing_region_count) {
		return false;
	}
	if (!consensus->valid) {
		return consensus->bpm == 0.0 && consensus->agreement == 0.0F &&
		       consensus->peak_prominence == 0.0F &&
		       consensus->candidate_separation == 0.0F &&
		       consensus->harmonic_strength == 0.0F &&
		       consensus->contributing_region_count == 0 &&
		       consensus->agreeing_region_count == 0 &&
		       !consensus->used_global_fallback &&
		       !consensus->conflicting;
	}
	if (consensus->bpm <= 0.0) {
		return false;
	}
	if (consensus->used_global_fallback) {
		return consensus->region_count == 0 &&
		       consensus->agreement == 0.0F && !consensus->conflicting;
	}
	return consensus->region_count > 0 && consensus->agreement > 0.0F &&
	       consensus->contributing_region_count > 0 &&
	       consensus->agreeing_region_count > 0;
}

static double confidence_score(const struct bpma_signal_quality *quality,
	const struct bpma_tempo_consensus_result *consensus) {
	const double duration =
		fmin(1.0, quality->analyzed_duration_seconds /
				  (double)BPMA_RESULT_TARGET_DURATION_SECONDS);
	const double active_onsets =
		fmin(1.0, (double)quality->active_onset_count /
				  (double)BPMA_RESULT_TARGET_ACTIVE_ONSETS);
	const double activity_span =
		quality->analyzed_duration_seconds > 0.0
			? quality->activity_span_seconds /
				  quality->analyzed_duration_seconds
			: 0.0;
	const double activity =
		BPMA_RESULT_ACTIVITY_COUNT_WEIGHT * active_onsets +
		BPMA_RESULT_ACTIVITY_SPAN_WEIGHT * activity_span;
	const double score = BPMA_RESULT_PEAK_PROMINENCE_WEIGHT *
				     consensus->peak_prominence +
			     BPMA_RESULT_CANDIDATE_SEPARATION_WEIGHT *
				     consensus->candidate_separation +
			     BPMA_RESULT_HARMONIC_STRENGTH_WEIGHT *
				     consensus->harmonic_strength +
			     BPMA_RESULT_DURATION_WEIGHT * duration +
			     BPMA_RESULT_ACTIVITY_WEIGHT * activity;
	if (consensus->used_global_fallback) {
		return score / (1.0 - BPMA_RESULT_REGIONAL_AGREEMENT_WEIGHT);
	}
	return score +
	       BPMA_RESULT_REGIONAL_AGREEMENT_WEIGHT * consensus->agreement;
}

static bool has_minimum_signal(const struct bpma_signal_quality *quality) {
	return quality->usable &&
	       quality->analyzed_duration_seconds >=
		       (double)BPMA_RESULT_MINIMUM_DURATION_SECONDS &&
	       quality->active_onset_count >=
		       BPMA_RESULT_MINIMUM_ACTIVE_ONSETS &&
	       quality->activity_span_seconds >=
		       (double)BPMA_RESULT_MINIMUM_ACTIVITY_SPAN_SECONDS &&
	       quality->normalization_rms >=
		       BPMA_RESULT_MINIMUM_NORMALIZATION_RMS;
}

enum bpma_result_status bpma_result_evaluate(
	const struct bpma_signal_quality *signal_quality,
	const struct bpma_tempo_consensus_result *tempo_consensus,
	struct bpm_result *out_result) {
	if (out_result == NULL) {
		return BPMA_RESULT_INVALID_ARGUMENT;
	}
	*out_result = (struct bpm_result){0};
	if (signal_quality == NULL || tempo_consensus == NULL) {
		return BPMA_RESULT_INVALID_ARGUMENT;
	}
	if (!signal_quality_is_valid(signal_quality) ||
		!consensus_is_valid(tempo_consensus)) {
		return BPMA_RESULT_INVALID_DATA;
	}
	if (!tempo_consensus->valid) {
		return BPMA_RESULT_OK;
	}
	if (!has_minimum_signal(signal_quality)) {
		return BPMA_RESULT_OK;
	}

	const double confidence =
		confidence_score(signal_quality, tempo_consensus);
	if (!isfinite(confidence) || confidence < 0.0 || confidence > 1.0) {
		return BPMA_RESULT_INVALID_DATA;
	}
	out_result->confidence = (float)confidence;
	if (tempo_consensus->conflicting ||
		tempo_consensus->harmonic_strength <
			BPMA_RESULT_MINIMUM_HARMONIC_STRENGTH ||
		(!tempo_consensus->used_global_fallback &&
			tempo_consensus->agreement <
				BPMA_RESULT_MINIMUM_REGIONAL_AGREEMENT) ||
		out_result->confidence < BPMA_RESULT_MINIMUM_CONFIDENCE) {
		return BPMA_RESULT_OK;
	}

	out_result->bpm = tempo_consensus->bpm;
	out_result->valid = true;
	return BPMA_RESULT_OK;
}

static double published_bpm(double bpm) {
	return round(bpm * BPMA_RESULT_STEPS_PER_BPM) /
	       BPMA_RESULT_STEPS_PER_BPM;
}

bool bpma_result_fit_range(
	struct bpm_result *result, double minimum_bpm, double maximum_bpm) {
	if (result == NULL || !result->valid || !isfinite(result->bpm) ||
		result->bpm <= 0.0 || !isfinite(minimum_bpm) ||
		!isfinite(maximum_bpm) || minimum_bpm <= 0.0 ||
		maximum_bpm <= minimum_bpm) {
		return false;
	}
	double bpm = result->bpm;
	while (published_bpm(bpm) > maximum_bpm) {
		bpm *= 0.5;
	}
	while (published_bpm(bpm) < minimum_bpm) {
		bpm *= 2.0;
	}
	if (published_bpm(bpm) > maximum_bpm) {
		return false;
	}
	result->bpm = published_bpm(bpm);
	return true;
}
