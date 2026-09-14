#include "analysis/onset.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
	BPMA_ONSET_INITIAL_ENVELOPE_CAPACITY = 1024,
};

struct bpma_onset {
	float *previous_magnitudes;
	float *envelope;
	float *band_envelopes;
	uint8_t *band_indices;
	size_t band_bin_counts[BPMA_ONSET_BAND_COUNT];
	size_t magnitude_count;
	size_t envelope_count;
	size_t envelope_capacity;
	size_t maximum_envelope_count;
	bool has_previous_spectrum;
};

struct flux_values {
	double full;
	double bands[BPMA_ONSET_BAND_COUNT];
};

static size_t band_index_for_frequency(double frequency_hz) {
	static const double upper_hz[BPMA_ONSET_BAND_COUNT - 1] = {
		200.0,
		400.0,
		800.0,
		1600.0,
		3200.0,
	};
	for (size_t band = 0; band + 1 < BPMA_ONSET_BAND_COUNT; ++band) {
		if (frequency_hz < upper_hz[band]) {
			return band;
		}
	}
	return BPMA_ONSET_BAND_COUNT - 1;
}

static bool initialize_bands(
	struct bpma_onset *onset, const struct bpma_onset_config *config) {
	for (size_t index = 0; index < config->magnitude_count; ++index) {
		if (config->first_bin > SIZE_MAX - index) {
			return false;
		}
		const size_t fft_bin = config->first_bin + index;
		const double frequency_hz = (double)fft_bin *
					    (double)config->sample_rate /
					    (double)config->frame_size;
		if (!isfinite(frequency_hz) || frequency_hz < 0.0) {
			return false;
		}
		const size_t band = band_index_for_frequency(frequency_hz);
		onset->band_indices[index] = (uint8_t)band;
		++onset->band_bin_counts[band];
	}
	return true;
}

enum bpma_onset_status bpma_onset_create(
	const struct bpma_onset_config *config, struct bpma_onset **out_onset) {
	if (out_onset == NULL) {
		return BPMA_ONSET_INVALID_ARGUMENT;
	}
	*out_onset = NULL;
	if (config == NULL) {
		return BPMA_ONSET_INVALID_ARGUMENT;
	}
	if (config->magnitude_count == 0 || config->sample_rate == 0 ||
		config->frame_size < 2 || config->first_bin == 0 ||
		config->maximum_envelope_count == 0 ||
		config->first_bin > SIZE_MAX - (config->magnitude_count - 1) ||
		config->magnitude_count > SIZE_MAX / sizeof(float) ||
		config->maximum_envelope_count > SIZE_MAX / sizeof(float) ||
		config->maximum_envelope_count >
			SIZE_MAX / BPMA_ONSET_BAND_COUNT / sizeof(float)) {
		return BPMA_ONSET_UNSUPPORTED_CONFIGURATION;
	}

	struct bpma_onset *onset = calloc(1, sizeof(*onset));
	if (onset == NULL) {
		return BPMA_ONSET_OUT_OF_MEMORY;
	}

	onset->previous_magnitudes = malloc(
		config->magnitude_count * sizeof(*onset->previous_magnitudes));
	onset->band_indices =
		malloc(config->magnitude_count * sizeof(*onset->band_indices));
	if (onset->previous_magnitudes == NULL || onset->band_indices == NULL) {
		free(onset->band_indices);
		free(onset->previous_magnitudes);
		free(onset);
		return BPMA_ONSET_OUT_OF_MEMORY;
	}
	if (!initialize_bands(onset, config)) {
		free(onset->band_indices);
		free(onset->previous_magnitudes);
		free(onset);
		return BPMA_ONSET_UNSUPPORTED_CONFIGURATION;
	}

	onset->magnitude_count = config->magnitude_count;
	onset->maximum_envelope_count = config->maximum_envelope_count;
	*out_onset = onset;
	return BPMA_ONSET_OK;
}

enum bpma_onset_status bpma_onset_reserve(
	struct bpma_onset *onset, size_t additional_count) {
	if (onset == NULL) {
		return BPMA_ONSET_INVALID_ARGUMENT;
	}
	if (additional_count >
		onset->maximum_envelope_count - onset->envelope_count) {
		return BPMA_ONSET_ENVELOPE_LIMIT;
	}

	const size_t required = onset->envelope_count + additional_count;
	if (required <= onset->envelope_capacity) {
		return BPMA_ONSET_OK;
	}

	size_t capacity = onset->envelope_capacity;
	if (capacity == 0) {
		capacity = BPMA_ONSET_INITIAL_ENVELOPE_CAPACITY;
		if (capacity > onset->maximum_envelope_count) {
			capacity = onset->maximum_envelope_count;
		}
	}
	while (capacity < required) {
		if (capacity > onset->maximum_envelope_count / 2) {
			capacity = onset->maximum_envelope_count;
		} else {
			capacity *= 2;
		}
	}

	float *envelope = malloc(capacity * sizeof(*envelope));
	float *band_envelopes = malloc(
		capacity * BPMA_ONSET_BAND_COUNT * sizeof(*band_envelopes));
	if (envelope == NULL || band_envelopes == NULL) {
		free(band_envelopes);
		free(envelope);
		return BPMA_ONSET_OUT_OF_MEMORY;
	}
	if (onset->envelope_count > 0) {
		memcpy(envelope, onset->envelope,
			onset->envelope_count * sizeof(*envelope));
		for (size_t band = 0; band < BPMA_ONSET_BAND_COUNT; ++band) {
			memcpy(&band_envelopes[band * capacity],
				&onset->band_envelopes
					[band * onset->envelope_capacity],
				onset->envelope_count *
					sizeof(*band_envelopes));
		}
	}
	free(onset->band_envelopes);
	free(onset->envelope);
	onset->envelope = envelope;
	onset->band_envelopes = band_envelopes;
	onset->envelope_capacity = capacity;
	return BPMA_ONSET_OK;
}

static enum bpma_onset_status calculate_flux(const struct bpma_onset *onset,
	const float *magnitudes, struct flux_values *out_flux) {
	double flux_sum = 0.0;
	double band_sums[BPMA_ONSET_BAND_COUNT] = {0};

	for (size_t index = 0; index < onset->magnitude_count; ++index) {
		const float magnitude = magnitudes[index];
		if (!isfinite(magnitude) || magnitude < 0.0F) {
			return BPMA_ONSET_NONFINITE_DATA;
		}
		if (!onset->has_previous_spectrum) {
			continue;
		}

		const double difference =
			(double)magnitude -
			(double)onset->previous_magnitudes[index];
		if (difference > 0.0) {
			flux_sum += difference;
			band_sums[onset->band_indices[index]] += difference;
		}
	}

	const double flux = onset->has_previous_spectrum
				    ? flux_sum / (double)onset->magnitude_count
				    : 0.0;
	if (!isfinite(flux) || flux < 0.0 || flux > FLT_MAX) {
		return BPMA_ONSET_NONFINITE_DATA;
	}
	out_flux->full = flux;
	for (size_t band = 0; band < BPMA_ONSET_BAND_COUNT; ++band) {
		const double band_flux =
			onset->has_previous_spectrum &&
					onset->band_bin_counts[band] > 0
				? band_sums[band] /
					  (double)onset->band_bin_counts[band]
				: 0.0;
		if (!isfinite(band_flux) || band_flux < 0.0 ||
			band_flux > FLT_MAX) {
			return BPMA_ONSET_NONFINITE_DATA;
		}
		out_flux->bands[band] = band_flux;
	}
	return BPMA_ONSET_OK;
}

enum bpma_onset_status bpma_onset_process(struct bpma_onset *onset,
	const float *magnitudes, size_t magnitude_count, float *out_flux) {
	if (onset == NULL || magnitudes == NULL || out_flux == NULL ||
		magnitude_count != onset->magnitude_count) {
		return BPMA_ONSET_INVALID_ARGUMENT;
	}
	if (onset->envelope_count == onset->envelope_capacity) {
		return BPMA_ONSET_CAPACITY_NOT_RESERVED;
	}

	struct flux_values flux = {0};
	const enum bpma_onset_status status =
		calculate_flux(onset, magnitudes, &flux);
	if (status != BPMA_ONSET_OK) {
		return status;
	}

	const float stored_flux = (float)flux.full;
	memcpy(onset->previous_magnitudes, magnitudes,
		onset->magnitude_count * sizeof(*magnitudes));
	onset->has_previous_spectrum = true;
	onset->envelope[onset->envelope_count] = stored_flux;
	for (size_t band = 0; band < BPMA_ONSET_BAND_COUNT; ++band) {
		onset->band_envelopes[band * onset->envelope_capacity +
				      onset->envelope_count] =
			(float)flux.bands[band];
	}
	++onset->envelope_count;
	*out_flux = stored_flux;
	return BPMA_ONSET_OK;
}

const float *bpma_onset_band_envelope(
	const struct bpma_onset *onset, size_t band_index, size_t *out_count) {
	if (out_count == NULL) {
		return NULL;
	}
	if (onset == NULL || band_index >= BPMA_ONSET_BAND_COUNT) {
		*out_count = 0;
		return NULL;
	}
	*out_count = onset->envelope_count;
	return onset->band_envelopes == NULL
		       ? NULL
		       : &onset->band_envelopes[band_index *
						onset->envelope_capacity];
}

const float *bpma_onset_envelope(
	const struct bpma_onset *onset, size_t *out_count) {
	if (out_count == NULL) {
		return NULL;
	}
	*out_count = onset == NULL ? 0 : onset->envelope_count;
	return onset == NULL ? NULL : onset->envelope;
}

size_t bpma_onset_maximum_envelope_count(const struct bpma_onset *onset) {
	return onset == NULL ? 0 : onset->maximum_envelope_count;
}

void bpma_onset_destroy(struct bpma_onset *onset) {
	if (onset == NULL) {
		return;
	}

	free(onset->envelope);
	free(onset->band_envelopes);
	free(onset->band_indices);
	free(onset->previous_magnitudes);
	free(onset);
}
