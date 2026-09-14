#ifndef BPMA_ANALYSIS_TEMPO_GRID_H
#define BPMA_ANALYSIS_TEMPO_GRID_H

#include <stdbool.h>
#include <stddef.h>

enum {
	BPMA_TEMPO_GRID_MAXIMUM_PHASE_ANCHORS = 8,
};

struct bpma_tempo_grid_context {
	const float *envelope;
	size_t count;
	size_t anchor_indices[BPMA_TEMPO_GRID_MAXIMUM_PHASE_ANCHORS];
	float anchor_strengths[BPMA_TEMPO_GRID_MAXIMUM_PHASE_ANCHORS];
	size_t anchor_count;
	double total_event_strength;
};

bool bpma_tempo_grid_prepare(const float *envelope, size_t count,
	struct bpma_tempo_grid_context *out_context);

bool bpma_tempo_grid_score_prepared(
	const struct bpma_tempo_grid_context *context, double lag,
	float *out_score);

// Measures how completely a phase-aligned beat grid explains salient onsets
bool bpma_tempo_grid_score(
	const float *envelope, size_t count, double lag, float *out_score);

#endif
