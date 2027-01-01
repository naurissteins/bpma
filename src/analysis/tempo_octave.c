#include "analysis/tempo_octave.h"

#include "analysis/tempo.h"
#include "analysis/tempo_correlation.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

enum {
	BPMA_TEMPO_OCTAVE_READINGS = 3,
	BPMA_TEMPO_OCTAVE_LOW_BAND = 1, // 200-400 Hz
	BPMA_TEMPO_OCTAVE_BAR_BEATS = 4,
};

static const double BPMA_TEMPO_OCTAVE_FACTORS[BPMA_TEMPO_OCTAVE_READINGS] = {
	1.0, 0.5, 2.0};

// Logistic weights fitted on tuning data, see dev.md
static const double BPMA_TEMPO_OCTAVE_CENTER_BPM = 112.0;
static const double BPMA_TEMPO_OCTAVE_DISTANCE_WEIGHT = -2.1;
static const double BPMA_TEMPO_OCTAVE_BEAT_WEIGHT = 3.9;
static const double BPMA_TEMPO_OCTAVE_BAR_WEIGHT = 3.8;
static const double BPMA_TEMPO_OCTAVE_LOW_BEAT_WEIGHT = -5.2;

// Lag rounding alone favors half-time by up to 0.066 on identical pulses
static const double BPMA_TEMPO_OCTAVE_HALVING_MARGIN = 0.07;

// Double-time needs real activity between the current beats
static const double BPMA_TEMPO_OCTAVE_DOUBLING_RATIO = 0.4;

struct reading {
	double bpm;
	double lag;
	double beat;
	double bar;
	double low_beat;
};

// Returns the strongest correlation within one hop, or zero past half the input
static bool correlation_near(
	const float *envelope, size_t count, double lag, double *out_score) {
	*out_score = 0.0;
	if (lag > (double)count / 2.0) {
		return true;
	}
	double strongest = -1.0;
	for (int step = -2; step <= 2; ++step) {
		const double candidate = lag + 0.5 * (double)step;
		float score = 0.0F;
		if (candidate < 1.0) {
			continue;
		}
		if (!bpma_tempo_correlation(
			    envelope, count, candidate, &score)) {
			return false;
		}
		strongest = fmax(strongest, (double)score);
	}
	*out_score = strongest;
	return true;
}

static bool measure_full_band(const float *envelope, size_t count,
	struct reading readings[BPMA_TEMPO_OCTAVE_READINGS]) {
	for (size_t index = 0; index < BPMA_TEMPO_OCTAVE_READINGS; ++index) {
		struct reading *reading = &readings[index];
		if (!correlation_near(
			    envelope, count, reading->lag, &reading->beat) ||
			!correlation_near(envelope, count,
				reading->lag *
					(double)BPMA_TEMPO_OCTAVE_BAR_BEATS,
				&reading->bar)) {
			return false;
		}
	}
	return true;
}

static bool measure_low_band(const float *envelope, size_t count,
	struct reading readings[BPMA_TEMPO_OCTAVE_READINGS]) {
	for (size_t index = 0; index < BPMA_TEMPO_OCTAVE_READINGS; ++index) {
		if (!correlation_near(envelope, count, readings[index].lag,
			    &readings[index].low_beat)) {
			return false;
		}
	}
	return true;
}

static double reading_score(const struct reading *reading) {
	const double distance =
		log2(reading->bpm / BPMA_TEMPO_OCTAVE_CENTER_BPM);
	return BPMA_TEMPO_OCTAVE_DISTANCE_WEIGHT * distance * distance +
	       BPMA_TEMPO_OCTAVE_BEAT_WEIGHT * reading->beat +
	       BPMA_TEMPO_OCTAVE_BAR_WEIGHT * reading->bar +
	       BPMA_TEMPO_OCTAVE_LOW_BEAT_WEIGHT * reading->low_beat;
}

static bool reading_is_allowed(
	const struct reading *reading, const struct reading *current) {
	if (reading->bpm < (double)BPMA_TEMPO_DEFAULT_MINIMUM_BPM ||
		reading->bpm > (double)BPMA_TEMPO_DEFAULT_MAXIMUM_BPM) {
		return false;
	}
	if (reading->bpm < current->bpm) {
		return reading->beat >
		       current->beat + BPMA_TEMPO_OCTAVE_HALVING_MARGIN;
	}
	return reading->beat >
	       fmax(0.0, current->beat) * BPMA_TEMPO_OCTAVE_DOUBLING_RATIO;
}

enum bpma_tempo_octave_status bpma_tempo_octave_select(
	const struct bpma_condition_config *config,
	const struct bpma_onset *onset, struct bpm_result *result) {
	if (!result->valid) {
		return BPMA_TEMPO_OCTAVE_OK;
	}
	size_t count = 0;
	size_t band_count = 0;
	const float *full = bpma_onset_envelope(onset, &count);
	const float *band = bpma_onset_band_envelope(
		onset, BPMA_TEMPO_OCTAVE_LOW_BAND, &band_count);
	if (full == NULL || band == NULL || count == 0 || band_count != count) {
		return BPMA_TEMPO_OCTAVE_INVALID_DATA;
	}
	float *conditioned = malloc(count * sizeof(*conditioned));
	if (conditioned == NULL) {
		return BPMA_TEMPO_OCTAVE_OUT_OF_MEMORY;
	}

	struct reading readings[BPMA_TEMPO_OCTAVE_READINGS] = {0};
	for (size_t index = 0; index < BPMA_TEMPO_OCTAVE_READINGS; ++index) {
		const double bpm =
			result->bpm * BPMA_TEMPO_OCTAVE_FACTORS[index];
		readings[index].bpm = bpm;
		readings[index].lag = 60.0 * (double)config->sample_rate /
				      ((double)config->hop_size * bpm);
	}
	struct bpma_signal_quality quality = {0};
	const bool measured =
		bpma_condition_envelope(config, full, count, conditioned,
			&quality) == BPMA_CONDITION_OK &&
		measure_full_band(conditioned, count, readings) &&
		bpma_condition_envelope(config, band, count, conditioned,
			&quality) == BPMA_CONDITION_OK &&
		measure_low_band(conditioned, count, readings);
	free(conditioned);
	if (!measured) {
		return BPMA_TEMPO_OCTAVE_INVALID_DATA;
	}

	size_t best = 0;
	for (size_t index = 1; index < BPMA_TEMPO_OCTAVE_READINGS; ++index) {
		if (reading_is_allowed(&readings[index], &readings[0]) &&
			reading_score(&readings[index]) >
				reading_score(&readings[best])) {
			best = index;
		}
	}
	result->bpm = readings[best].bpm;
	return BPMA_TEMPO_OCTAVE_OK;
}
