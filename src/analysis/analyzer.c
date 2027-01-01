#include "analysis/analyzer.h"

#include "analysis/condition.h"
#include "analysis/onset.h"
#include "analysis/spectrum.h"
#include "analysis/tempo_consensus.h"
#include "analysis/tempo_fallback.h"
#include "analysis/tempo_octave.h"
#include "analysis/tempo_sharpen.h"

#include <stdlib.h>
#include <string.h>

enum {
	BPMA_ANALYZER_TARGET_FRAME_MS = 46,
	BPMA_ANALYZER_MIN_FRAME_SIZE = 256,
	BPMA_ANALYZER_MAX_FRAME_SIZE = 8192,
	BPMA_ANALYZER_HOP_DIVISOR = 4,
};

enum analyzer_state {
	ANALYZER_ACTIVE = 0,
	ANALYZER_FINISHED,
	ANALYZER_FAILED,
};

struct bpma_analyzer {
	struct bpma_spectrum *spectrum;
	struct bpma_onset *onset;
	struct bpma_tempo_consensus *tempo_consensus;
	float *frame;
	float *conditioned_envelope;
	size_t frame_size;
	size_t hop_size;
	size_t buffered_samples;
	size_t conditioned_count;
	uint64_t frame_count;
	uint32_t sample_rate;
	bpma_analyzer_spectrum_observer observer;
	void *observer_context;
	struct bpma_signal_quality signal_quality;
	struct bpma_tempo_consensus_result tempo_consensus_result;
	struct bpm_result result;
	enum analyzer_state state;
};

static size_t maximum_envelope_count(const struct bpma_analyzer *analyzer) {
	const uint64_t maximum_samples = (uint64_t)analyzer->sample_rate *
					 BPMA_ANALYZER_MAX_DURATION_SECONDS;
	return (size_t)((maximum_samples + (uint64_t)analyzer->hop_size - 1) /
			(uint64_t)analyzer->hop_size);
}

static size_t select_frame_size(uint32_t sample_rate) {
	const uint64_t target =
		((uint64_t)sample_rate * BPMA_ANALYZER_TARGET_FRAME_MS +
			UINT64_C(500)) /
		UINT64_C(1000);
	size_t lower = BPMA_ANALYZER_MIN_FRAME_SIZE;

	while (lower < BPMA_ANALYZER_MAX_FRAME_SIZE && lower * 2 <= target) {
		lower *= 2;
	}

	if (lower == BPMA_ANALYZER_MAX_FRAME_SIZE) {
		return lower;
	}

	const size_t upper = lower * 2;
	return target - lower < upper - target ? lower : upper;
}

enum bpma_analyzer_status bpma_analyzer_create(uint32_t sample_rate,
	bpma_analyzer_spectrum_observer observer, void *observer_context,
	struct bpma_analyzer **out_analyzer) {
	if (out_analyzer == NULL) {
		return BPMA_ANALYZER_INVALID_ARGUMENT;
	}
	*out_analyzer = NULL;

	if (sample_rate < BPMA_ANALYZER_MIN_SAMPLE_RATE ||
		sample_rate > BPMA_ANALYZER_MAX_SAMPLE_RATE) {
		return BPMA_ANALYZER_UNSUPPORTED_SAMPLE_RATE;
	}

	struct bpma_analyzer *analyzer = calloc(1, sizeof(*analyzer));
	if (analyzer == NULL) {
		return BPMA_ANALYZER_OUT_OF_MEMORY;
	}

	analyzer->frame_size = select_frame_size(sample_rate);
	analyzer->hop_size = analyzer->frame_size / BPMA_ANALYZER_HOP_DIVISOR;
	analyzer->sample_rate = sample_rate;
	analyzer->frame =
		malloc(analyzer->frame_size * sizeof(*analyzer->frame));
	if (analyzer->frame == NULL) {
		free(analyzer);
		return BPMA_ANALYZER_OUT_OF_MEMORY;
	}

	const struct bpma_spectrum_config spectrum_config = {
		.sample_rate = sample_rate,
		.frame_size = analyzer->frame_size,
	};
	const enum bpma_spectrum_status spectrum_status =
		bpma_spectrum_create(&spectrum_config, &analyzer->spectrum);
	if (spectrum_status != BPMA_SPECTRUM_OK) {
		free(analyzer->frame);
		free(analyzer);
		return spectrum_status == BPMA_SPECTRUM_OUT_OF_MEMORY
			       ? BPMA_ANALYZER_OUT_OF_MEMORY
			       : BPMA_ANALYZER_ANALYSIS_FAILED;
	}

	const struct bpma_onset_config onset_config = {
		.magnitude_count =
			bpma_spectrum_magnitude_count(analyzer->spectrum),
		.maximum_envelope_count = maximum_envelope_count(analyzer),
		.sample_rate = sample_rate,
		.frame_size = analyzer->frame_size,
		.first_bin = bpma_spectrum_first_bin(analyzer->spectrum),
	};
	const enum bpma_onset_status onset_status =
		bpma_onset_create(&onset_config, &analyzer->onset);
	if (onset_status != BPMA_ONSET_OK) {
		bpma_spectrum_destroy(analyzer->spectrum);
		free(analyzer->frame);
		free(analyzer);
		return onset_status == BPMA_ONSET_OUT_OF_MEMORY
			       ? BPMA_ANALYZER_OUT_OF_MEMORY
			       : BPMA_ANALYZER_ANALYSIS_FAILED;
	}

	const struct bpma_tempo_config tempo_config = {
		.sample_rate = sample_rate,
		.hop_size = analyzer->hop_size,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
	};
	const enum bpma_tempo_status tempo_status = bpma_tempo_consensus_create(
		&tempo_config, &analyzer->tempo_consensus);
	if (tempo_status != BPMA_TEMPO_OK) {
		bpma_onset_destroy(analyzer->onset);
		bpma_spectrum_destroy(analyzer->spectrum);
		free(analyzer->frame);
		free(analyzer);
		return tempo_status == BPMA_TEMPO_OUT_OF_MEMORY
			       ? BPMA_ANALYZER_OUT_OF_MEMORY
			       : BPMA_ANALYZER_ANALYSIS_FAILED;
	}

	analyzer->observer = observer;
	analyzer->observer_context = observer_context;
	*out_analyzer = analyzer;
	return BPMA_ANALYZER_OK;
}

static enum bpma_analyzer_status emit_frame(struct bpma_analyzer *analyzer) {
	if (analyzer->frame_count == UINT64_MAX) {
		analyzer->state = ANALYZER_FAILED;
		return BPMA_ANALYZER_FRAME_LIMIT;
	}

	const float *magnitudes = NULL;
	size_t magnitude_count = 0;
	if (bpma_spectrum_process(analyzer->spectrum, analyzer->frame,
		    analyzer->frame_size, &magnitudes,
		    &magnitude_count) != BPMA_SPECTRUM_OK) {
		analyzer->state = ANALYZER_FAILED;
		return BPMA_ANALYZER_ANALYSIS_FAILED;
	}
	float flux = 0.0F;
	if (bpma_onset_process(analyzer->onset, magnitudes, magnitude_count,
		    &flux) != BPMA_ONSET_OK) {
		analyzer->state = ANALYZER_FAILED;
		return BPMA_ANALYZER_ANALYSIS_FAILED;
	}

	if (analyzer->observer != NULL) {
		analyzer->observer(magnitudes,
			bpma_spectrum_first_bin(analyzer->spectrum),
			magnitude_count, analyzer->observer_context);
	}
	++analyzer->frame_count;

	const size_t retained = analyzer->frame_size - analyzer->hop_size;
	memmove(analyzer->frame, &analyzer->frame[analyzer->hop_size],
		retained * sizeof(*analyzer->frame));
	analyzer->buffered_samples = retained;
	return BPMA_ANALYZER_OK;
}

static size_t count_emitted_frames(
	const struct bpma_analyzer *analyzer, size_t sample_count) {
	const size_t samples_until_frame =
		analyzer->frame_size - analyzer->buffered_samples;
	if (sample_count < samples_until_frame) {
		return 0;
	}
	return 1 + (sample_count - samples_until_frame) / analyzer->hop_size;
}

static enum bpma_analyzer_status reserve_envelope(
	struct bpma_analyzer *analyzer, size_t sample_count) {
	const size_t frame_count = count_emitted_frames(analyzer, sample_count);
	const enum bpma_onset_status status =
		bpma_onset_reserve(analyzer->onset, frame_count);
	if (status == BPMA_ONSET_OK) {
		return BPMA_ANALYZER_OK;
	}

	analyzer->state = ANALYZER_FAILED;
	if (status == BPMA_ONSET_OUT_OF_MEMORY) {
		return BPMA_ANALYZER_OUT_OF_MEMORY;
	}
	if (status == BPMA_ONSET_ENVELOPE_LIMIT) {
		return BPMA_ANALYZER_ENVELOPE_LIMIT;
	}
	return BPMA_ANALYZER_ANALYSIS_FAILED;
}

enum bpma_analyzer_status bpma_analyzer_push(struct bpma_analyzer *analyzer,
	const float *samples, size_t sample_count) {
	if (analyzer == NULL || (samples == NULL && sample_count > 0)) {
		return BPMA_ANALYZER_INVALID_ARGUMENT;
	}
	if (analyzer->state != ANALYZER_ACTIVE) {
		return BPMA_ANALYZER_INVALID_STATE;
	}
	const enum bpma_analyzer_status reserve_status =
		reserve_envelope(analyzer, sample_count);
	if (reserve_status != BPMA_ANALYZER_OK) {
		return reserve_status;
	}

	size_t consumed = 0;
	while (consumed < sample_count) {
		const size_t needed =
			analyzer->frame_size - analyzer->buffered_samples;
		const size_t remaining = sample_count - consumed;
		const size_t copied = needed < remaining ? needed : remaining;
		memcpy(&analyzer->frame[analyzer->buffered_samples],
			&samples[consumed], copied * sizeof(*samples));
		analyzer->buffered_samples += copied;
		consumed += copied;

		if (analyzer->buffered_samples == analyzer->frame_size) {
			const enum bpma_analyzer_status status =
				emit_frame(analyzer);
			if (status != BPMA_ANALYZER_OK) {
				return status;
			}
		}
	}

	return BPMA_ANALYZER_OK;
}

enum bpma_analyzer_status bpma_analyzer_finish(struct bpma_analyzer *analyzer) {
	if (analyzer == NULL) {
		return BPMA_ANALYZER_INVALID_ARGUMENT;
	}
	if (analyzer->state != ANALYZER_ACTIVE) {
		return BPMA_ANALYZER_INVALID_STATE;
	}

	size_t envelope_count = 0;
	const float *raw_envelope =
		bpma_onset_envelope(analyzer->onset, &envelope_count);
	if (envelope_count > 0) {
		analyzer->conditioned_envelope =
			malloc(envelope_count *
				sizeof(*analyzer->conditioned_envelope));
		if (analyzer->conditioned_envelope == NULL) {
			analyzer->state = ANALYZER_FAILED;
			return BPMA_ANALYZER_OUT_OF_MEMORY;
		}
	}
	const struct bpma_condition_config config = {
		.sample_rate = analyzer->sample_rate,
		.hop_size = analyzer->hop_size,
	};
	if (bpma_condition_envelope(&config, raw_envelope, envelope_count,
		    analyzer->conditioned_envelope,
		    &analyzer->signal_quality) != BPMA_CONDITION_OK) {
		free(analyzer->conditioned_envelope);
		analyzer->conditioned_envelope = NULL;
		analyzer->state = ANALYZER_FAILED;
		return BPMA_ANALYZER_ANALYSIS_FAILED;
	}
	const enum bpma_tempo_fallback_status tempo_status =
		bpma_tempo_fallback_analyze(&config, analyzer->onset,
			analyzer->conditioned_envelope, envelope_count,
			&analyzer->signal_quality, analyzer->tempo_consensus,
			&analyzer->tempo_consensus_result, &analyzer->result);
	if (tempo_status != BPMA_TEMPO_FALLBACK_OK) {
		free(analyzer->conditioned_envelope);
		analyzer->conditioned_envelope = NULL;
		analyzer->state = ANALYZER_FAILED;
		return tempo_status == BPMA_TEMPO_FALLBACK_OUT_OF_MEMORY
			       ? BPMA_ANALYZER_OUT_OF_MEMORY
			       : BPMA_ANALYZER_ANALYSIS_FAILED;
	}

	const enum bpma_tempo_octave_status octave_status =
		bpma_tempo_octave_select(
			&config, analyzer->onset, &analyzer->result);
	if (octave_status != BPMA_TEMPO_OCTAVE_OK) {
		free(analyzer->conditioned_envelope);
		analyzer->conditioned_envelope = NULL;
		analyzer->state = ANALYZER_FAILED;
		return octave_status == BPMA_TEMPO_OCTAVE_OUT_OF_MEMORY
			       ? BPMA_ANALYZER_OUT_OF_MEMORY
			       : BPMA_ANALYZER_ANALYSIS_FAILED;
	}
	bpma_tempo_sharpen(&config, analyzer->conditioned_envelope,
		envelope_count, &analyzer->result);

	analyzer->conditioned_count = envelope_count;
	analyzer->buffered_samples = 0;
	analyzer->state = ANALYZER_FINISHED;
	return BPMA_ANALYZER_OK;
}

uint32_t bpma_analyzer_sample_rate(const struct bpma_analyzer *analyzer) {
	return analyzer == NULL ? 0 : analyzer->sample_rate;
}

size_t bpma_analyzer_frame_size(const struct bpma_analyzer *analyzer) {
	return analyzer == NULL ? 0 : analyzer->frame_size;
}

size_t bpma_analyzer_hop_size(const struct bpma_analyzer *analyzer) {
	return analyzer == NULL ? 0 : analyzer->hop_size;
}

uint64_t bpma_analyzer_frame_count(const struct bpma_analyzer *analyzer) {
	return analyzer == NULL ? 0 : analyzer->frame_count;
}

const float *bpma_analyzer_raw_flux_envelope(
	const struct bpma_analyzer *analyzer, size_t *out_count) {
	if (out_count == NULL) {
		return NULL;
	}
	if (analyzer == NULL) {
		*out_count = 0;
		return NULL;
	}
	return bpma_onset_envelope(analyzer->onset, out_count);
}

const float *bpma_analyzer_conditioned_onset_envelope(
	const struct bpma_analyzer *analyzer, size_t *out_count) {
	if (out_count == NULL) {
		return NULL;
	}
	if (analyzer == NULL || analyzer->state != ANALYZER_FINISHED) {
		*out_count = 0;
		return NULL;
	}
	*out_count = analyzer->conditioned_count;
	return analyzer->conditioned_envelope;
}

bool bpma_analyzer_signal_quality(const struct bpma_analyzer *analyzer,
	struct bpma_signal_quality *out_quality) {
	if (analyzer == NULL || out_quality == NULL ||
		analyzer->state != ANALYZER_FINISHED) {
		return false;
	}
	*out_quality = analyzer->signal_quality;
	return true;
}

bool bpma_analyzer_tempo_consensus(const struct bpma_analyzer *analyzer,
	struct bpma_tempo_consensus_result *out_result) {
	if (analyzer == NULL || out_result == NULL ||
		analyzer->state != ANALYZER_FINISHED) {
		return false;
	}
	*out_result = analyzer->tempo_consensus_result;
	return true;
}

bool bpma_analyzer_result(
	const struct bpma_analyzer *analyzer, struct bpm_result *out_result) {
	if (analyzer == NULL || out_result == NULL ||
		analyzer->state != ANALYZER_FINISHED) {
		return false;
	}
	*out_result = analyzer->result;
	return true;
}

size_t bpma_analyzer_maximum_envelope_count(
	const struct bpma_analyzer *analyzer) {
	return analyzer == NULL
		       ? 0
		       : bpma_onset_maximum_envelope_count(analyzer->onset);
}

void bpma_analyzer_destroy(struct bpma_analyzer *analyzer) {
	if (analyzer == NULL) {
		return;
	}

	free(analyzer->frame);
	free(analyzer->conditioned_envelope);
	bpma_onset_destroy(analyzer->onset);
	bpma_tempo_consensus_destroy(analyzer->tempo_consensus);
	bpma_spectrum_destroy(analyzer->spectrum);
	free(analyzer);
}
