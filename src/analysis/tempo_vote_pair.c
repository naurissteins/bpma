#include "analysis/tempo_vote_pair.h"

#include "analysis/tempo_vote.h"

#include <math.h>

static const double BPMA_TEMPO_VOTE_MAXIMUM_BPM = 180.0;
// Cross-method voting trades the standard 0.30 floor for stricter agreement
static const float BPMA_TEMPO_VOTE_MINIMUM_AGREEMENT = 0.75F;
static const float BPMA_TEMPO_VOTE_MINIMUM_HARMONIC_STRENGTH = 0.25F;
static const float BPMA_TEMPO_VOTE_MINIMUM_CONFIDENCE = 0.60F;
static const size_t BPMA_TEMPO_VOTE_MINIMUM_REGIONS = 2;

static bool consensuses_are_related(
	const struct bpma_tempo_consensus_result *first,
	const struct bpma_tempo_consensus_result *second) {
	return first->valid && second->valid &&
	       bpma_tempo_classify_relation(first->bpm, second->bpm) !=
		       BPMA_TEMPO_UNRELATED;
}

static bool vote_is_strong(const struct bpma_tempo_consensus_result *consensus,
	const struct bpm_result *result) {
	return consensus->valid && !consensus->conflicting &&
	       consensus->bpm <= BPMA_TEMPO_VOTE_MAXIMUM_BPM &&
	       consensus->agreement >= BPMA_TEMPO_VOTE_MINIMUM_AGREEMENT &&
	       consensus->harmonic_strength >=
		       BPMA_TEMPO_VOTE_MINIMUM_HARMONIC_STRENGTH &&
	       consensus->agreeing_region_count >=
		       BPMA_TEMPO_VOTE_MINIMUM_REGIONS &&
	       isfinite(result->confidence) &&
	       result->confidence >= BPMA_TEMPO_VOTE_MINIMUM_CONFIDENCE;
}

bool bpma_tempo_vote_pair_corroborate(struct bpm_result *result,
	const struct bpma_tempo_consensus_result *autocorrelation,
	const struct bpm_result *autocorrelation_result,
	const struct bpma_tempo_consensus_result *joint,
	const struct bpm_result *joint_result,
	const struct bpma_tempo_consensus_result *reference) {
	if (result == NULL || autocorrelation == NULL ||
		autocorrelation_result == NULL || joint == NULL ||
		joint_result == NULL || reference == NULL ||
		!reference->valid || !reference->conflicting ||
		reference->agreeing_region_count <
			BPMA_TEMPO_VOTE_MINIMUM_REGIONS ||
		!vote_is_strong(autocorrelation, autocorrelation_result) ||
		!vote_is_strong(joint, joint_result) ||
		!consensuses_are_related(reference, autocorrelation) ||
		!consensuses_are_related(autocorrelation, joint)) {
		return false;
	}
	*result = (struct bpm_result){
		.bpm = autocorrelation->bpm,
		.confidence = fminf(autocorrelation_result->confidence,
			joint_result->confidence),
		.valid = true,
	};
	return true;
}

enum bpma_tempo_status bpma_tempo_vote_pair_analyze(
	const struct bpma_tempo_config *config,
	const struct bpma_signal_quality *signal_quality, const float *envelope,
	size_t count, const struct bpma_tempo_consensus_result *reference,
	struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result, bool *out_accepted) {
	if (config == NULL || signal_quality == NULL || envelope == NULL ||
		reference == NULL || out_consensus == NULL ||
		out_result == NULL || out_accepted == NULL) {
		return BPMA_TEMPO_INVALID_ARGUMENT;
	}
	*out_accepted = false;
	if (!reference->valid || !reference->conflicting ||
		reference->agreeing_region_count <
			BPMA_TEMPO_VOTE_MINIMUM_REGIONS) {
		return BPMA_TEMPO_OK;
	}

	struct bpma_tempo_vote *autocorrelation = NULL;
	struct bpma_tempo_vote *joint = NULL;
	enum bpma_tempo_status status =
		bpma_tempo_vote_create(config, &autocorrelation);
	struct bpma_tempo_config joint_config = *config;
	joint_config.periodicity_method = BPMA_TEMPO_CORRELATION_TEMPOGRAM;
	if (status == BPMA_TEMPO_OK) {
		status = bpma_tempo_vote_create(&joint_config, &joint);
	}
	struct bpma_tempo_consensus_result autocorrelation_consensus = {0};
	struct bpma_tempo_consensus_result joint_consensus = {0};
	if (status == BPMA_TEMPO_OK) {
		status = bpma_tempo_vote_analyze(autocorrelation, envelope,
			count, &autocorrelation_consensus);
	}
	if (status == BPMA_TEMPO_OK) {
		status = bpma_tempo_vote_analyze(
			joint, envelope, count, &joint_consensus);
	}
	struct bpm_result autocorrelation_result = {0};
	struct bpm_result joint_result = {0};
	const bool evaluated =
		status == BPMA_TEMPO_OK &&
		bpma_result_evaluate(signal_quality, &autocorrelation_consensus,
			&autocorrelation_result) == BPMA_RESULT_OK &&
		bpma_result_evaluate(signal_quality, &joint_consensus,
			&joint_result) == BPMA_RESULT_OK;
	*out_accepted =
		evaluated &&
		bpma_tempo_vote_pair_corroborate(out_result,
			&autocorrelation_consensus, &autocorrelation_result,
			&joint_consensus, &joint_result, reference);
	if (*out_accepted) {
		*out_consensus = autocorrelation_consensus;
	}
	bpma_tempo_vote_destroy(joint);
	bpma_tempo_vote_destroy(autocorrelation);
	return status;
}
