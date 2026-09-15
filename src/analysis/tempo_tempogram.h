#ifndef BPMA_ANALYSIS_TEMPO_TEMPOGRAM_H
#define BPMA_ANALYSIS_TEMPO_TEMPOGRAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct bpma_tempo_tempogram_context {
	const float *envelope;
	size_t count;
	size_t window_size;
	size_t stride;
};

struct bpma_tempo_tempogram_config {
	uint32_t sample_rate;
	size_t hop_size;
};

bool bpma_tempo_tempogram_prepare(const float *envelope, size_t count,
	const struct bpma_tempo_tempogram_config *config,
	struct bpma_tempo_tempogram_context *out_context);

// Averages normalized Fourier salience over six-second Hann windows
bool bpma_tempo_tempogram_score_prepared(
	const struct bpma_tempo_tempogram_context *context, double lag,
	float *out_score);

// Retains only lag evidence shared by autocorrelation and local Fourier views
bool bpma_tempo_joint_score_prepared(
	const struct bpma_tempo_tempogram_context *context, double lag,
	float *out_score);

#endif
