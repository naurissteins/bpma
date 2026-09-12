#include "analysis/fft.h"

#include <kiss_fftr.h>

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>

struct bpma_fft {
	kiss_fftr_cfg plan;
	kiss_fft_cpx *scratch_bins;
	size_t input_size;
	size_t bin_count;
};

static bool is_power_of_two(size_t value) {
	return value > 0 && (value & (value - 1)) == 0;
}

static bool is_supported_size(size_t input_size) {
	return input_size >= BPMA_FFT_MIN_INPUT_SIZE &&
	       input_size <= BPMA_FFT_MAX_INPUT_SIZE &&
	       is_power_of_two(input_size);
}

enum bpma_fft_status bpma_fft_create(
	size_t input_size, struct bpma_fft **out_fft) {
	if (out_fft == NULL) {
		return BPMA_FFT_INVALID_ARGUMENT;
	}
	*out_fft = NULL;

	if (!is_supported_size(input_size)) {
		return BPMA_FFT_UNSUPPORTED_SIZE;
	}

	struct bpma_fft *fft = calloc(1, sizeof(*fft));
	if (fft == NULL) {
		return BPMA_FFT_OUT_OF_MEMORY;
	}

	fft->input_size = input_size;
	fft->bin_count = input_size / 2 + 1;
	fft->scratch_bins = calloc(fft->bin_count, sizeof(*fft->scratch_bins));
	if (fft->scratch_bins == NULL) {
		free(fft);
		return BPMA_FFT_OUT_OF_MEMORY;
	}

	fft->plan = kiss_fftr_alloc((int)input_size, 0, NULL, NULL);
	if (fft->plan == NULL) {
		free(fft->scratch_bins);
		free(fft);
		return BPMA_FFT_OUT_OF_MEMORY;
	}

	*out_fft = fft;
	return BPMA_FFT_OK;
}

enum bpma_fft_status bpma_fft_forward(struct bpma_fft *fft, const float *input,
	size_t input_count, struct bpma_fft_bin *output, size_t output_count) {
	if (fft == NULL || input == NULL || output == NULL ||
		input_count != fft->input_size ||
		output_count != fft->bin_count) {
		return BPMA_FFT_INVALID_ARGUMENT;
	}

	for (size_t index = 0; index < input_count; ++index) {
		if (!isfinite(input[index])) {
			return BPMA_FFT_NONFINITE_DATA;
		}
	}

	kiss_fftr(fft->plan, input, fft->scratch_bins);

	for (size_t index = 0; index < output_count; ++index) {
		if (!isfinite(fft->scratch_bins[index].r) ||
			!isfinite(fft->scratch_bins[index].i)) {
			return BPMA_FFT_NONFINITE_DATA;
		}
	}

	for (size_t index = 0; index < output_count; ++index) {
		output[index].real = fft->scratch_bins[index].r;
		output[index].imaginary = fft->scratch_bins[index].i;
	}

	return BPMA_FFT_OK;
}

size_t bpma_fft_input_size(const struct bpma_fft *fft) {
	return fft == NULL ? 0 : fft->input_size;
}

size_t bpma_fft_bin_count(const struct bpma_fft *fft) {
	return fft == NULL ? 0 : fft->bin_count;
}

void bpma_fft_destroy(struct bpma_fft *fft) {
	if (fft == NULL) {
		return;
	}

	kiss_fftr_free(fft->plan);
	free(fft->scratch_bins);
	free(fft);
}
