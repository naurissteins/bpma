#ifndef BPMA_ANALYSIS_SPECTRUM_H
#define BPMA_ANALYSIS_SPECTRUM_H

#include <stddef.h>
#include <stdint.h>

enum {
	BPMA_SPECTRUM_MIN_FREQUENCY_HZ = 20,
	BPMA_SPECTRUM_MAX_FREQUENCY_HZ = 16000,
};

enum bpma_spectrum_status {
	BPMA_SPECTRUM_OK = 0,
	BPMA_SPECTRUM_INVALID_ARGUMENT,
	BPMA_SPECTRUM_UNSUPPORTED_CONFIGURATION,
	BPMA_SPECTRUM_OUT_OF_MEMORY,
	BPMA_SPECTRUM_NONFINITE_DATA,
};

struct bpma_spectrum;

struct bpma_spectrum_config {
	uint32_t sample_rate;
	size_t frame_size;
};

enum bpma_spectrum_status bpma_spectrum_create(
	const struct bpma_spectrum_config *config,
	struct bpma_spectrum **out_spectrum);

// magnitudes are borrowed until the next process call or destruction
enum bpma_spectrum_status bpma_spectrum_process(struct bpma_spectrum *spectrum,
	const float *samples, size_t sample_count, const float **out_magnitudes,
	size_t *out_magnitude_count);

uint32_t bpma_spectrum_sample_rate(const struct bpma_spectrum *spectrum);
size_t bpma_spectrum_frame_size(const struct bpma_spectrum *spectrum);
size_t bpma_spectrum_first_bin(const struct bpma_spectrum *spectrum);
size_t bpma_spectrum_magnitude_count(const struct bpma_spectrum *spectrum);
double bpma_spectrum_bin_frequency_hz(
	const struct bpma_spectrum *spectrum, size_t magnitude_index);
float bpma_spectrum_hann_coefficient(
	const struct bpma_spectrum *spectrum, size_t sample_index);

void bpma_spectrum_destroy(struct bpma_spectrum *spectrum);

#endif
