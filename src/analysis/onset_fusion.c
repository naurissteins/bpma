#include "analysis/onset_fusion.h"

#include <float.h>
#include <math.h>
#include <string.h>

static const double BPMA_ONSET_FUSION_MINIMUM_BAND_RMS = 1.0e-6;

static bool add_band(float *output, const float *band, size_t count) {
	for (size_t index = 0; index < count; ++index) {
		const double sum = (double)output[index] + (double)band[index];
		if (!isfinite(sum) || sum > FLT_MAX) {
			return false;
		}
		output[index] = (float)sum;
	}
	return true;
}

static bool normalize(float *output, size_t count) {
	double square_sum = 0.0;
	for (size_t index = 0; index < count; ++index) {
		const double value = (double)output[index];
		square_sum += value * value;
	}
	if (!isfinite(square_sum)) {
		return false;
	}
	if (square_sum == 0.0) {
		return true;
	}
	const double rms = sqrt(square_sum / (double)count);
	if (!isfinite(rms) || rms <= 0.0) {
		return false;
	}
	for (size_t index = 0; index < count; ++index) {
		const double value = (double)output[index] / rms;
		if (!isfinite(value) || value > FLT_MAX) {
			return false;
		}
		output[index] = (float)value;
	}
	return true;
}

enum bpma_onset_fusion_status bpma_onset_fuse_bands(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, float *output, float *scratch,
	size_t count, size_t *out_active_band_count) {
	if (config == NULL || onset == NULL || out_active_band_count == NULL ||
		(count > 0 && (output == NULL || scratch == NULL ||
				      output == scratch))) {
		return BPMA_ONSET_FUSION_INVALID_ARGUMENT;
	}
	*out_active_band_count = 0;
	if (count == 0) {
		return BPMA_ONSET_FUSION_OK;
	}
	memset(output, 0, count * sizeof(*output));

	for (size_t band = 0; band < BPMA_ONSET_BAND_COUNT; ++band) {
		size_t band_count = 0;
		const float *raw =
			bpma_onset_band_envelope(onset, band, &band_count);
		struct bpma_signal_quality quality = {0};
		if (raw == NULL || band_count != count ||
			bpma_condition_envelope(config, raw, count, scratch,
				&quality) != BPMA_CONDITION_OK) {
			return BPMA_ONSET_FUSION_INVALID_DATA;
		}
		if (!quality.usable ||
			quality.normalization_rms <
				BPMA_ONSET_FUSION_MINIMUM_BAND_RMS) {
			continue;
		}
		if (!add_band(output, scratch, count)) {
			return BPMA_ONSET_FUSION_INVALID_DATA;
		}
		++*out_active_band_count;
	}

	if (*out_active_band_count > 0 && !normalize(output, count)) {
		return BPMA_ONSET_FUSION_INVALID_DATA;
	}
	return BPMA_ONSET_FUSION_OK;
}
