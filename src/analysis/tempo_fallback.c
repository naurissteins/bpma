#include "analysis/tempo_fallback.h"

#include "analysis/onset_fusion.h"

#include <stdlib.h>
#include <string.h>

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
		if (analyze_fallback(signal_quality, consensus, fused,
			    envelope_count, &fallback_consensus,
			    &fallback_result) &&
			fallback_result.valid) {
			*out_consensus = fallback_consensus;
			*out_result = fallback_result;
			memcpy(conditioned_envelope, fused,
				envelope_count * sizeof(*fused));
		}
	}
	free(scratch);
	free(fused);
	return status;
}
