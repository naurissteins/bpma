#include "analysis/tempo_fallback.h"

#include "analysis/onset_fusion.h"
#include "analysis/tempo_band_vote.h"
#include "analysis/tempo_vote_pair.h"

#include <stdlib.h>
#include <string.h>

static const double BPMA_TEMPO_CORROBORATION_MAXIMUM_BPM = 180.0;
static const size_t BPMA_TEMPO_EVENT_MINIMUM_REFERENCE_REGIONS = 2;

static bool tempo_analysis_completed(enum bpma_tempo_status status) {
	return status == BPMA_TEMPO_OK ||
	       status == BPMA_TEMPO_INSUFFICIENT_DATA;
}

static enum bpma_tempo_fallback_status analyze_primary(const float *envelope,
	size_t count, const struct bpma_signal_quality *signal_quality,
	struct bpma_tempo_consensus *consensus,
	struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result) {
	if (count > 0 && !tempo_analysis_completed(bpma_tempo_consensus_analyze(
				 consensus, envelope, count, out_consensus))) {
		return BPMA_TEMPO_FALLBACK_INVALID_DATA;
	}
	if (bpma_result_evaluate(signal_quality, out_consensus, out_result) !=
		BPMA_RESULT_OK) {
		return BPMA_TEMPO_FALLBACK_INVALID_DATA;
	}
	return BPMA_TEMPO_FALLBACK_OK;
}

static bool analyze_fallback(const struct bpma_signal_quality *signal_quality,
	struct bpma_tempo_consensus *consensus, const float *envelope,
	size_t count, struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result) {
	const enum bpma_tempo_status tempo_status =
		bpma_tempo_consensus_analyze(
			consensus, envelope, count, out_consensus);
	return tempo_analysis_completed(tempo_status) &&
	       bpma_result_evaluate(signal_quality, out_consensus,
		       out_result) == BPMA_RESULT_OK;
}

static enum bpma_tempo_fallback_status analyze_periodicity_fallback(
	const struct bpma_condition_config *config,
	enum bpma_tempo_periodicity_method periodicity_method,
	const struct bpma_signal_quality *signal_quality, const float *envelope,
	size_t count, struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result) {
	const struct bpma_tempo_config tempo_config = {
		.sample_rate = config->sample_rate,
		.hop_size = config->hop_size,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
		.periodicity_method = periodicity_method,
	};
	struct bpma_tempo_consensus *consensus = NULL;
	const enum bpma_tempo_status create_status =
		bpma_tempo_consensus_create(&tempo_config, &consensus);
	if (create_status != BPMA_TEMPO_OK) {
		return create_status == BPMA_TEMPO_OUT_OF_MEMORY
			       ? BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY
			       : BPMA_TEMPO_FALLBACK_INVALID_DATA;
	}
	const bool completed = analyze_fallback(signal_quality, consensus,
		envelope, count, out_consensus, out_result);
	bpma_tempo_consensus_destroy(consensus);
	return completed ? BPMA_TEMPO_FALLBACK_OK
			 : BPMA_TEMPO_FALLBACK_INVALID_DATA;
}

static bool consensus_is_related(
	const struct bpma_tempo_consensus_result *first,
	const struct bpma_tempo_consensus_result *second) {
	return first->valid && second->valid &&
	       bpma_tempo_classify_relation(first->bpm, second->bpm) !=
		       BPMA_TEMPO_UNRELATED;
}

static bool reference_can_corroborate(
	const struct bpma_tempo_consensus_result *reference,
	size_t minimum_reference_regions) {
	return reference->valid &&
	       reference->agreeing_region_count >= minimum_reference_regions &&
	       reference->bpm <= BPMA_TEMPO_CORROBORATION_MAXIMUM_BPM;
}

static bool reference_has_broad_agreement(
	const struct bpma_tempo_consensus_result *reference) {
	return reference->region_count > 0 &&
	       reference->agreeing_region_count >=
		       reference->region_count - reference->region_count / 3;
}

static const struct bpma_tempo_consensus_result *corroborating_consensus(
	const struct bpma_tempo_consensus_result *corroborator,
	const struct bpma_tempo_consensus_result *first_reference,
	const struct bpma_tempo_consensus_result *second_reference) {
	if (consensus_is_related(first_reference, corroborator)) {
		return first_reference;
	}
	return consensus_is_related(second_reference, corroborator)
		       ? second_reference
		       : NULL;
}

bool bpma_tempo_fallback_corroborate(struct bpm_result *result,
	struct bpma_tempo_consensus_result *corroborator,
	const struct bpma_tempo_consensus_result *first_reference,
	const struct bpma_tempo_consensus_result *second_reference,
	size_t minimum_reference_regions) {
	if (result == NULL || corroborator == NULL || first_reference == NULL ||
		second_reference == NULL || !result->valid) {
		return false;
	}
	const struct bpma_tempo_consensus_result *reference =
		corroborating_consensus(
			corroborator, first_reference, second_reference);
	if (reference == NULL ||
		reference->agreeing_region_count < minimum_reference_regions ||
		reference->bpm > BPMA_TEMPO_CORROBORATION_MAXIMUM_BPM) {
		return false;
	}
	corroborator->bpm = reference->bpm;
	result->bpm = reference->bpm;
	return true;
}

static enum bpma_tempo_fallback_status analyze_corroborator(
	const struct bpma_condition_config *config,
	enum bpma_tempo_periodicity_method periodicity_method,
	const struct bpma_signal_quality *signal_quality, const float *envelope,
	size_t count, const struct bpma_tempo_consensus_result *first_reference,
	const struct bpma_tempo_consensus_result *second_reference,
	struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result, bool *out_accepted) {
	struct bpma_tempo_consensus_result corroborator_consensus = {0};
	struct bpm_result corroborator_result = {0};
	const size_t minimum_reference_regions =
		periodicity_method == BPMA_TEMPO_ONSET_INTERVAL ||
				periodicity_method == BPMA_TEMPO_BEAT_GRID ||
				periodicity_method == BPMA_TEMPO_COMB_FILTER ||
				periodicity_method ==
					BPMA_TEMPO_FOURIER_TEMPOGRAM ||
				periodicity_method ==
					BPMA_TEMPO_CORRELATION_TEMPOGRAM
			? BPMA_TEMPO_EVENT_MINIMUM_REFERENCE_REGIONS
			: 0;
	if (minimum_reference_regions > 0 &&
		!reference_can_corroborate(
			first_reference, minimum_reference_regions) &&
		!reference_can_corroborate(
			second_reference, minimum_reference_regions)) {
		*out_accepted = false;
		return BPMA_TEMPO_FALLBACK_OK;
	}
	if ((periodicity_method == BPMA_TEMPO_COMB_FILTER ||
		    periodicity_method == BPMA_TEMPO_FOURIER_TEMPOGRAM) &&
		!reference_has_broad_agreement(first_reference) &&
		!reference_has_broad_agreement(second_reference)) {
		*out_accepted = false;
		return BPMA_TEMPO_FALLBACK_OK;
	}
	const enum bpma_tempo_fallback_status status =
		analyze_periodicity_fallback(config, periodicity_method,
			signal_quality, envelope, count,
			&corroborator_consensus, &corroborator_result);
	*out_accepted = status == BPMA_TEMPO_FALLBACK_OK &&
			bpma_tempo_fallback_corroborate(&corroborator_result,
				&corroborator_consensus, first_reference,
				second_reference, minimum_reference_regions);
	if (*out_accepted) {
		*out_consensus = corroborator_consensus;
		*out_result = corroborator_result;
	}
	return status;
}

enum bpma_tempo_fallback_status bpma_tempo_fallback_analyze(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, float *conditioned_envelope,
	size_t envelope_count, const struct bpma_signal_quality *signal_quality,
	struct bpma_tempo_consensus *consensus,
	struct bpma_tempo_consensus_result *out_consensus,
	struct bpm_result *out_result) {
	if (config == NULL || onset == NULL || signal_quality == NULL ||
		consensus == NULL || out_consensus == NULL ||
		out_result == NULL ||
		(envelope_count > 0 && conditioned_envelope == NULL)) {
		return BPMA_TEMPO_FALLBACK_INVALID_ARGUMENT;
	}

	enum bpma_tempo_fallback_status status =
		analyze_primary(conditioned_envelope, envelope_count,
			signal_quality, consensus, out_consensus, out_result);
	if (status != BPMA_TEMPO_FALLBACK_OK || out_result->valid ||
		envelope_count == 0) {
		return status;
	}
	const struct bpma_tempo_consensus_result primary_consensus =
		*out_consensus;
	bool corroborated = false;
	const enum bpma_tempo_periodicity_method full_band_corroborators[] = {
		BPMA_TEMPO_FOURIER,
		BPMA_TEMPO_ONSET_INTERVAL,
		BPMA_TEMPO_BEAT_GRID,
		BPMA_TEMPO_COMB_FILTER,
		BPMA_TEMPO_FOURIER_TEMPOGRAM,
		BPMA_TEMPO_CORRELATION_TEMPOGRAM,
	};
	for (size_t index = 0;
		index < sizeof(full_band_corroborators) /
				sizeof(full_band_corroborators[0]);
		++index) {
		status = analyze_corroborator(config,
			full_band_corroborators[index], signal_quality,
			conditioned_envelope, envelope_count,
			&primary_consensus, &primary_consensus, out_consensus,
			out_result, &corroborated);
		if (status == BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY) {
			return status;
		}
		if (corroborated) {
			return BPMA_TEMPO_FALLBACK_OK;
		}
	}
	const struct bpma_tempo_config vote_config = {
		.sample_rate = config->sample_rate,
		.hop_size = config->hop_size,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
	};
	const enum bpma_tempo_status vote_status = bpma_tempo_vote_pair_analyze(
		&vote_config, signal_quality, conditioned_envelope,
		envelope_count, &primary_consensus, out_consensus, out_result,
		&corroborated);
	if (vote_status == BPMA_TEMPO_OUT_OF_MEMORY) {
		return BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY;
	}
	if (vote_status != BPMA_TEMPO_OK) {
		return BPMA_TEMPO_FALLBACK_INVALID_DATA;
	}
	if (corroborated) {
		return BPMA_TEMPO_FALLBACK_OK;
	}
	float *fused = malloc(envelope_count * sizeof(*fused));
	float *scratch = malloc(envelope_count * sizeof(*scratch));
	if (fused == NULL || scratch == NULL) {
		free(scratch);
		free(fused);
		return BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY;
	}
	size_t active_band_count = 0;
	status = bpma_onset_fuse_bands(config, onset, fused, scratch,
			 envelope_count,
			 &active_band_count) == BPMA_ONSET_FUSION_OK
			 ? BPMA_TEMPO_FALLBACK_OK
			 : BPMA_TEMPO_FALLBACK_INVALID_DATA;
	if (status == BPMA_TEMPO_FALLBACK_OK && active_band_count > 0) {
		struct bpma_tempo_consensus_result fallback_consensus = {0};
		struct bpm_result fallback_result = {0};
		bool accepted =
			analyze_fallback(signal_quality, consensus, fused,
				envelope_count, &fallback_consensus,
				&fallback_result) &&
			fallback_result.valid;
		if (!accepted) {
			const struct bpma_tempo_consensus_result
				autocorrelation_consensus = fallback_consensus;
			const enum bpma_tempo_periodicity_method
				fused_corroborators[] = {
					BPMA_TEMPO_FOURIER,
					BPMA_TEMPO_ONSET_INTERVAL,
					BPMA_TEMPO_BEAT_GRID,
				};
			for (size_t index = 0;
				!accepted &&
				index < sizeof(fused_corroborators) /
						sizeof(fused_corroborators[0]);
				++index) {
				const enum bpma_tempo_fallback_status
					corroborator_status = analyze_corroborator(
						config,
						fused_corroborators[index],
						signal_quality, fused,
						envelope_count,
						&primary_consensus,
						&autocorrelation_consensus,
						&fallback_consensus,
						&fallback_result, &accepted);
				if (corroborator_status ==
					BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY) {
					status = corroborator_status;
					break;
				}
			}
		}
		if (accepted) {
			*out_consensus = fallback_consensus;
			*out_result = fallback_result;
			memcpy(conditioned_envelope, fused,
				envelope_count * sizeof(*fused));
		}
	}
	if (status == BPMA_TEMPO_FALLBACK_OK && !out_result->valid) {
		struct bpma_tempo_band_vote_result band_vote = {0};
		const enum bpma_tempo_band_vote_status band_status =
			bpma_tempo_band_vote_analyze(config, onset,
				conditioned_envelope, envelope_count,
				&primary_consensus, &band_vote);
		if (band_status == BPMA_TEMPO_BAND_VOTE_OUT_OF_MEMORY) {
			status = BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY;
		} else if (band_status == BPMA_TEMPO_BAND_VOTE_INVALID_DATA) {
			status = BPMA_TEMPO_FALLBACK_INVALID_DATA;
		} else if (band_status == BPMA_TEMPO_BAND_VOTE_OK &&
			   band_vote.valid) {
			out_consensus->bpm = band_vote.bpm;
			*out_result = (struct bpm_result){
				.bpm = band_vote.bpm,
				.confidence = band_vote.confidence,
				.valid = true,
			};
		}
	}
	free(scratch);
	free(fused);
	return status;
}
