#include "analysis/spectrum.h"

#include "analysis/fft.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>

static const double BPMA_PI = 3.14159265358979323846264338327950288;

struct bpma_spectrum {
	struct bpma_fft *fft;
	float *window;
	float *fft_input;
	struct bpma_fft_bin *fft_bins;
	float *magnitudes;
	double window_normalization;
	size_t frame_size;
	size_t fft_bin_count;
	size_t first_bin;
	size_t magnitude_count;
	uint32_t sample_rate;
};

static enum bpma_spectrum_status map_fft_create_status(
	enum bpma_fft_status status) {
	if (status == BPMA_FFT_OUT_OF_MEMORY) {
		return BPMA_SPECTRUM_OUT_OF_MEMORY;
	}
	return BPMA_SPECTRUM_UNSUPPORTED_CONFIGURATION;
}

static enum bpma_spectrum_status allocate_buffers(
	struct bpma_spectrum *spectrum) {
	spectrum->window =
		calloc(spectrum->frame_size, sizeof(*spectrum->window));
	spectrum->fft_input =
		calloc(spectrum->frame_size, sizeof(*spectrum->fft_input));
	spectrum->fft_bins =
		calloc(spectrum->fft_bin_count, sizeof(*spectrum->fft_bins));
	spectrum->magnitudes = calloc(
		spectrum->magnitude_count, sizeof(*spectrum->magnitudes));

	if (spectrum->window == NULL || spectrum->fft_input == NULL ||
		spectrum->fft_bins == NULL || spectrum->magnitudes == NULL) {
		return BPMA_SPECTRUM_OUT_OF_MEMORY;
	}
	return BPMA_SPECTRUM_OK;
}

static enum bpma_spectrum_status initialize_window(
	struct bpma_spectrum *spectrum) {
	double window_sum = 0.0;
	const double denominator = (double)(spectrum->frame_size - 1);

	for (size_t index = 0; index < spectrum->frame_size; ++index) {
		const double phase =
			2.0 * BPMA_PI * (double)index / denominator;
		const double coefficient = 0.5 - 0.5 * cos(phase);
		if (!isfinite(coefficient) || coefficient < 0.0 ||
			coefficient > 1.0) {
			return BPMA_SPECTRUM_NONFINITE_DATA;
		}
		spectrum->window[index] = (float)coefficient;
		window_sum += (double)spectrum->window[index];
	}

	if (!isfinite(window_sum) || window_sum <= 0.0) {
		return BPMA_SPECTRUM_NONFINITE_DATA;
	}
	spectrum->window_normalization = 1.0 / window_sum;
	return BPMA_SPECTRUM_OK;
}

static bool configure_bin_range(struct bpma_spectrum *spectrum) {
	const uint64_t frame_size = (uint64_t)spectrum->frame_size;
	const uint64_t sample_rate = (uint64_t)spectrum->sample_rate;
	const uint64_t minimum_numerator =
		(uint64_t)BPMA_SPECTRUM_MIN_FREQUENCY_HZ * frame_size;
	const uint64_t maximum_numerator =
		(uint64_t)BPMA_SPECTRUM_MAX_FREQUENCY_HZ * frame_size;

	uint64_t first_bin =
		(minimum_numerator + sample_rate - 1) / sample_rate;
	if (first_bin < 1) {
		first_bin = 1;
	}

	uint64_t last_bin = maximum_numerator / sample_rate;
	const uint64_t nyquist_bin = frame_size / 2;
	if (last_bin > nyquist_bin) {
		last_bin = nyquist_bin;
	}
	if (first_bin > last_bin) {
		return false;
	}

	spectrum->first_bin = (size_t)first_bin;
	spectrum->magnitude_count = (size_t)(last_bin - first_bin + 1);
	return true;
}

enum bpma_spectrum_status bpma_spectrum_create(
	const struct bpma_spectrum_config *config,
	struct bpma_spectrum **out_spectrum) {
	if (out_spectrum == NULL) {
		return BPMA_SPECTRUM_INVALID_ARGUMENT;
	}
	*out_spectrum = NULL;
	if (config == NULL) {
		return BPMA_SPECTRUM_INVALID_ARGUMENT;
	}
	if (config->sample_rate == 0) {
		return BPMA_SPECTRUM_UNSUPPORTED_CONFIGURATION;
	}

	struct bpma_spectrum *spectrum = calloc(1, sizeof(*spectrum));
	if (spectrum == NULL) {
		return BPMA_SPECTRUM_OUT_OF_MEMORY;
	}

	spectrum->sample_rate = config->sample_rate;
	spectrum->frame_size = config->frame_size;
	const enum bpma_fft_status fft_status =
		bpma_fft_create(config->frame_size, &spectrum->fft);
	if (fft_status != BPMA_FFT_OK) {
		free(spectrum);
		return map_fft_create_status(fft_status);
	}

	spectrum->fft_bin_count = bpma_fft_bin_count(spectrum->fft);
	if (!configure_bin_range(spectrum)) {
		bpma_spectrum_destroy(spectrum);
		return BPMA_SPECTRUM_UNSUPPORTED_CONFIGURATION;
	}

	enum bpma_spectrum_status status = allocate_buffers(spectrum);
	if (status == BPMA_SPECTRUM_OK) {
		status = initialize_window(spectrum);
	}
	if (status != BPMA_SPECTRUM_OK) {
		bpma_spectrum_destroy(spectrum);
		return status;
	}

	*out_spectrum = spectrum;
	return BPMA_SPECTRUM_OK;
}

static enum bpma_spectrum_status prepare_fft_input(
	struct bpma_spectrum *spectrum, const float *samples) {
	for (size_t index = 0; index < spectrum->frame_size; ++index) {
		const double windowed = (double)samples[index] *
					(double)spectrum->window[index] *
					spectrum->window_normalization;
		if (!isfinite(windowed) || windowed > FLT_MAX ||
			windowed < -FLT_MAX) {
			return BPMA_SPECTRUM_NONFINITE_DATA;
		}
		spectrum->fft_input[index] = (float)windowed;
	}
	return BPMA_SPECTRUM_OK;
}

static enum bpma_spectrum_status calculate_magnitudes(
	struct bpma_spectrum *spectrum) {
	const size_t nyquist_bin = spectrum->frame_size / 2;

	for (size_t index = 0; index < spectrum->magnitude_count; ++index) {
		const size_t fft_bin = spectrum->first_bin + index;
		const struct bpma_fft_bin bin = spectrum->fft_bins[fft_bin];
		const double one_sided_scale =
			fft_bin == nyquist_bin ? 1.0 : 2.0;
		const double real = (double)bin.real;
		const double imaginary = (double)bin.imaginary;
		// Squared floats cannot overflow a double, so hypot is unneeded
		const double magnitude =
			sqrt(real * real + imaginary * imaginary) *
			one_sided_scale;
		if (!isfinite(magnitude) || magnitude > FLT_MAX) {
			return BPMA_SPECTRUM_NONFINITE_DATA;
		}
		spectrum->magnitudes[index] = (float)magnitude;
	}
	return BPMA_SPECTRUM_OK;
}

enum bpma_spectrum_status bpma_spectrum_process(struct bpma_spectrum *spectrum,
	const float *samples, size_t sample_count, const float **out_magnitudes,
	size_t *out_magnitude_count) {
	if (out_magnitudes == NULL || out_magnitude_count == NULL) {
		return BPMA_SPECTRUM_INVALID_ARGUMENT;
	}
	*out_magnitudes = NULL;
	*out_magnitude_count = 0;
	if (spectrum == NULL || samples == NULL ||
		sample_count != spectrum->frame_size) {
		return BPMA_SPECTRUM_INVALID_ARGUMENT;
	}

	enum bpma_spectrum_status status = prepare_fft_input(spectrum, samples);
	if (status != BPMA_SPECTRUM_OK) {
		return status;
	}

	const enum bpma_fft_status fft_status = bpma_fft_forward(spectrum->fft,
		spectrum->fft_input, spectrum->frame_size, spectrum->fft_bins,
		spectrum->fft_bin_count);
	if (fft_status != BPMA_FFT_OK) {
		return fft_status == BPMA_FFT_NONFINITE_DATA
			       ? BPMA_SPECTRUM_NONFINITE_DATA
			       : BPMA_SPECTRUM_INVALID_ARGUMENT;
	}

	status = calculate_magnitudes(spectrum);
	if (status != BPMA_SPECTRUM_OK) {
		return status;
	}

	*out_magnitudes = spectrum->magnitudes;
	*out_magnitude_count = spectrum->magnitude_count;
	return BPMA_SPECTRUM_OK;
}

uint32_t bpma_spectrum_sample_rate(const struct bpma_spectrum *spectrum) {
	return spectrum == NULL ? 0 : spectrum->sample_rate;
}

size_t bpma_spectrum_frame_size(const struct bpma_spectrum *spectrum) {
	return spectrum == NULL ? 0 : spectrum->frame_size;
}

size_t bpma_spectrum_first_bin(const struct bpma_spectrum *spectrum) {
	return spectrum == NULL ? 0 : spectrum->first_bin;
}

size_t bpma_spectrum_magnitude_count(const struct bpma_spectrum *spectrum) {
	return spectrum == NULL ? 0 : spectrum->magnitude_count;
}

double bpma_spectrum_bin_frequency_hz(
	const struct bpma_spectrum *spectrum, size_t magnitude_index) {
	if (spectrum == NULL || magnitude_index >= spectrum->magnitude_count) {
		return 0.0;
	}
	const size_t fft_bin = spectrum->first_bin + magnitude_index;
	return (double)fft_bin * (double)spectrum->sample_rate /
	       (double)spectrum->frame_size;
}

float bpma_spectrum_hann_coefficient(
	const struct bpma_spectrum *spectrum, size_t sample_index) {
	if (spectrum == NULL || sample_index >= spectrum->frame_size) {
		return 0.0F;
	}
	return spectrum->window[sample_index];
}

void bpma_spectrum_destroy(struct bpma_spectrum *spectrum) {
	if (spectrum == NULL) {
		return;
	}

	free(spectrum->magnitudes);
	free(spectrum->fft_bins);
	free(spectrum->fft_input);
	free(spectrum->window);
	bpma_fft_destroy(spectrum->fft);
	free(spectrum);
}
