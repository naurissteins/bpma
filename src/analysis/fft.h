#ifndef BPMA_ANALYSIS_FFT_H
#define BPMA_ANALYSIS_FFT_H

#include <stddef.h>

enum {
	BPMA_FFT_MIN_INPUT_SIZE = 256,
	BPMA_FFT_MAX_INPUT_SIZE = 8192,
};

enum bpma_fft_status {
	BPMA_FFT_OK = 0,
	BPMA_FFT_INVALID_ARGUMENT,
	BPMA_FFT_UNSUPPORTED_SIZE,
	BPMA_FFT_OUT_OF_MEMORY,
	BPMA_FFT_NONFINITE_DATA,
};

struct bpma_fft_bin {
	float real;
	float imaginary;
};

struct bpma_fft;

enum bpma_fft_status bpma_fft_create(
	size_t input_size, struct bpma_fft **out_fft);

// input contains input_size real samples
// output contains input_size / 2 + 1 bins from DC through Nyquist
// input and output are borrowed, caller-owned, and non-overlapping
enum bpma_fft_status bpma_fft_forward(struct bpma_fft *fft, const float *input,
	size_t input_count, struct bpma_fft_bin *output, size_t output_count);

size_t bpma_fft_input_size(const struct bpma_fft *fft);
size_t bpma_fft_bin_count(const struct bpma_fft *fft);

void bpma_fft_destroy(struct bpma_fft *fft);

#endif
