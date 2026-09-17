#include "analysis/tempo_band_vote.h"

#include "analysis/tempo.h"
#include "analysis/tempo_vote.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

enum {
	BPMA_TEMPO_BAND_MINIMUM_SUPPORT = 4,
	BPMA_TEMPO_BAND_MINIMUM_REGIONS = 2,
};

static const float BPMA_TEMPO_BAND_MINIMUM_HARMONIC_STRENGTH = 0.10F;
static const float BPMA_TEMPO_BAND_REFERENCE_MAXIMUM_HARMONIC_STRENGTH = 0.30F;
static const float BPMA_TEMPO_BAND_DIRECT_MINIMUM_HARMONIC_STRENGTH = 0.25F;
static const float BPMA_TEMPO_BAND_MINIMUM_CONFIDENCE = 0.60F;
static const float BPMA_TEMPO_BAND_CONFIDENCE_BASE = 0.35F;
static const float BPMA_TEMPO_BAND_CONFIDENCE_SUPPORT_WEIGHT = 0.30F;
static const float BPMA_TEMPO_BAND_CONFIDENCE_AGREEMENT_WEIGHT = 0.20F;
static const float BPMA_TEMPO_BAND_CONFIDENCE_HARMONIC_WEIGHT = 0.15F;

static bool evidence_is_eligible(
	const struct bpma_tempo_band_evidence *evidence) {
	return evidence->valid && isfinite(evidence->bpm) &&
	       evidence->bpm > 0.0 && isfinite(evidence->agreement) &&
	       evidence->agreement >= 0.0F && evidence->agreement <= 1.0F &&
	       isfinite(evidence->harmonic_strength) &&
	       evidence->harmonic_strength >=
		       BPMA_TEMPO_BAND_MINIMUM_HARMONIC_STRENGTH &&
	       evidence->harmonic_strength <= 1.0F;
}

static double aligned_bpm(double bpm, double reference_bpm) {
	while (bpm > reference_bpm * 1.5) {
		bpm *= 0.5;
	}
	while (bpm * 1.5 < reference_bpm) {
		bpm *= 2.0;
	}
	return bpm;
}

static bool group_precedes(size_t support, double weight, size_t best_support,
	double best_weight) {
	return support > best_support ||
	       (support == best_support && weight > best_weight);
}

bool bpma_tempo_band_vote_select(
	const struct bpma_tempo_band_evidence *evidence, size_t count,
	double global_bpm, struct bpma_tempo_band_vote_result *out_result) {
	if (evidence == NULL || count == 0 || out_result == NULL ||
		!isfinite(global_bpm) || global_bpm <= 0.0) {
		return false;
	}
	*out_result = (struct bpma_tempo_band_vote_result){0};
	size_t eligible_count = 0;
	for (size_t index = 0; index < count; ++index) {
		eligible_count +=
			evidence_is_eligible(&evidence[index]) ? 1 : 0;
	}

	size_t best_anchor = 0;
	size_t best_support = 0;
	double best_weight = 0.0;
	for (size_t anchor = 0; anchor < count; ++anchor) {
		if (!evidence_is_eligible(&evidence[anchor])) {
			continue;
		}
		size_t support = 0;
		double weight = 0.0;
		for (size_t index = 0; index < count; ++index) {
			if (evidence_is_eligible(&evidence[index]) &&
				bpma_tempo_classify_relation(
					evidence[anchor].bpm,
					evidence[index].bpm) !=
					BPMA_TEMPO_UNRELATED) {
				++support;
				weight += (double)evidence[index].agreement *
					  (double)evidence[index]
						  .harmonic_strength;
			}
		}
		if (group_precedes(
			    support, weight, best_support, best_weight)) {
			best_anchor = anchor;
			best_support = support;
			best_weight = weight;
		}
	}
	if (best_support < BPMA_TEMPO_BAND_MINIMUM_SUPPORT) {
		return true;
	}
	const double band_agreement =
		(double)best_support / (double)eligible_count;
	if (band_agreement < 2.0 / 3.0) {
		return true;
	}

	double weighted_bpm = 0.0;
	double weight_sum = 0.0;
	double agreement_sum = 0.0;
	double harmonic_sum = 0.0;
	for (size_t index = 0; index < count; ++index) {
		if (!evidence_is_eligible(&evidence[index]) ||
			bpma_tempo_classify_relation(evidence[best_anchor].bpm,
				evidence[index].bpm) == BPMA_TEMPO_UNRELATED) {
			continue;
		}
		const double weight = (double)evidence[index].agreement *
				      (double)evidence[index].harmonic_strength;
		weighted_bpm += weight * aligned_bpm(evidence[index].bpm,
						 evidence[best_anchor].bpm);
		weight_sum += weight;
		agreement_sum += (double)evidence[index].agreement;
		harmonic_sum += (double)evidence[index].harmonic_strength;
	}
	if (!isfinite(weighted_bpm) || !isfinite(weight_sum) ||
		weight_sum <= 0.0) {
		return false;
	}
	const double class_bpm = weighted_bpm / weight_sum;
	const enum bpma_tempo_relation global_relation =
		bpma_tempo_classify_relation(class_bpm, global_bpm);
	if (!isfinite(class_bpm) || global_relation == BPMA_TEMPO_UNRELATED) {
		return true;
	}

	const double regional_agreement = agreement_sum / (double)best_support;
	const double harmonic_strength = harmonic_sum / (double)best_support;
	if (global_relation == BPMA_TEMPO_SAME_TIME &&
		harmonic_strength <
			(double)BPMA_TEMPO_BAND_DIRECT_MINIMUM_HARMONIC_STRENGTH) {
		return true;
	}
	const double confidence =
		(double)BPMA_TEMPO_BAND_CONFIDENCE_BASE +
		(double)BPMA_TEMPO_BAND_CONFIDENCE_SUPPORT_WEIGHT *
			band_agreement +
		(double)BPMA_TEMPO_BAND_CONFIDENCE_AGREEMENT_WEIGHT *
			regional_agreement +
		(double)BPMA_TEMPO_BAND_CONFIDENCE_HARMONIC_WEIGHT *
			harmonic_strength;
	if (!isfinite(confidence)) {
		return false;
	}
	if (confidence < (double)BPMA_TEMPO_BAND_MINIMUM_CONFIDENCE) {
		return true;
	}
	*out_result = (struct bpma_tempo_band_vote_result){
		.bpm = aligned_bpm(class_bpm, global_bpm),
		.confidence = (float)fmin(1.0, confidence),
		.eligible_band_count = eligible_count,
		.supporting_band_count = best_support,
		.valid = true,
	};
	return true;
}

static enum bpma_tempo_band_vote_status map_tempo_status(
	enum bpma_tempo_status status) {
	return status == BPMA_TEMPO_OUT_OF_MEMORY
		       ? BPMA_TEMPO_BAND_VOTE_OUT_OF_MEMORY
		       : BPMA_TEMPO_BAND_VOTE_INVALID_DATA;
}

enum bpma_tempo_band_vote_status bpma_tempo_band_vote_analyze(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, const float *conditioned_envelope,
	size_t envelope_count,
	const struct bpma_tempo_consensus_result *reference,
	struct bpma_tempo_band_vote_result *out_result) {
	if (config == NULL || onset == NULL || conditioned_envelope == NULL ||
		envelope_count == 0 ||
		envelope_count > SIZE_MAX / sizeof(float) ||
		reference == NULL || out_result == NULL) {
		return BPMA_TEMPO_BAND_VOTE_INVALID_ARGUMENT;
	}
	*out_result = (struct bpma_tempo_band_vote_result){0};
	if (!reference->valid || !isfinite(reference->harmonic_strength) ||
		reference->harmonic_strength >=
			BPMA_TEMPO_BAND_REFERENCE_MAXIMUM_HARMONIC_STRENGTH) {
		return BPMA_TEMPO_BAND_VOTE_OK;
	}
	const struct bpma_tempo_config tempo_config = {
		.sample_rate = config->sample_rate,
		.hop_size = config->hop_size,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
		.periodicity_method = BPMA_TEMPO_CORRELATION_TEMPOGRAM,
	};
	struct bpma_tempo_vote *vote = NULL;
	enum bpma_tempo_status tempo_status =
		bpma_tempo_vote_create(&tempo_config, &vote);
	if (tempo_status != BPMA_TEMPO_OK) {
		return map_tempo_status(tempo_status);
	}
	float *scratch = malloc(envelope_count * sizeof(*scratch));
	if (scratch == NULL) {
		bpma_tempo_vote_destroy(vote);
		return BPMA_TEMPO_BAND_VOTE_OUT_OF_MEMORY;
	}
	struct bpma_tempo_band_evidence evidence[BPMA_ONSET_BAND_COUNT] = {0};
	for (size_t band = 0; band < BPMA_ONSET_BAND_COUNT; ++band) {
		size_t count = 0;
		const float *raw =
			bpma_onset_band_envelope(onset, band, &count);
		struct bpma_signal_quality quality = {0};
		struct bpma_tempo_consensus_result consensus = {0};
		if (raw == NULL || count != envelope_count ||
			bpma_condition_envelope(config, raw, count, scratch,
				&quality) != BPMA_CONDITION_OK) {
			free(scratch);
			bpma_tempo_vote_destroy(vote);
			return BPMA_TEMPO_BAND_VOTE_INVALID_DATA;
		}
		tempo_status = bpma_tempo_vote_analyze(
			vote, scratch, count, &consensus);
		if (tempo_status != BPMA_TEMPO_OK) {
			free(scratch);
			bpma_tempo_vote_destroy(vote);
			return map_tempo_status(tempo_status);
		}
		evidence[band] = (struct bpma_tempo_band_evidence){
			.bpm = consensus.bpm,
			.agreement = consensus.agreement,
			.harmonic_strength = consensus.harmonic_strength,
			.valid = quality.usable &&
				 quality.normalization_rms >= 1.0e-6 &&
				 consensus.valid &&
				 consensus.usable_region_count >=
					 BPMA_TEMPO_BAND_MINIMUM_REGIONS &&
				 consensus.agreeing_region_count >=
					 BPMA_TEMPO_BAND_MINIMUM_REGIONS,
		};
	}
	struct bpma_tempo_config global_config = tempo_config;
	global_config.periodicity_method = BPMA_TEMPO_AUTOCORRELATION;
	struct bpma_tempo *global = NULL;
	tempo_status = bpma_tempo_create(&global_config, &global);
	if (tempo_status == BPMA_TEMPO_OK) {
		tempo_status = bpma_tempo_score(
			global, conditioned_envelope, envelope_count);
	}
	const struct bpma_tempo_candidate *candidate =
		tempo_status == BPMA_TEMPO_OK
			? bpma_tempo_selected_candidate(global)
			: NULL;
	bool selected = true;
	if (candidate != NULL) {
		selected = bpma_tempo_band_vote_select(evidence,
			BPMA_ONSET_BAND_COUNT, candidate->bpm, out_result);
	}
	bpma_tempo_destroy(global);
	free(scratch);
	bpma_tempo_vote_destroy(vote);
	if (tempo_status == BPMA_TEMPO_INSUFFICIENT_DATA) {
		return BPMA_TEMPO_BAND_VOTE_OK;
	}
	if (tempo_status != BPMA_TEMPO_OK) {
		return map_tempo_status(tempo_status);
	}
	return selected ? BPMA_TEMPO_BAND_VOTE_OK
			: BPMA_TEMPO_BAND_VOTE_INVALID_DATA;
}
