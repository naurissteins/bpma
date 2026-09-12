#include "analysis/analyzer.h"

#include "analysis/spectrum.h"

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
	float *frame;
	size_t frame_size;
	size_t hop_size;
	size_t buffered_samples;
	uint64_t frame_count;
	uint32_t sample_rate;
	bpma_analyzer_spectrum_observer observer;
	void *observer_context;
	enum analyzer_state state;
};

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

enum bpma_analyzer_status bpma_analyzer_push(struct bpma_analyzer *analyzer,
	const float *samples, size_t sample_count) {
	if (analyzer == NULL || (samples == NULL && sample_count > 0)) {
		return BPMA_ANALYZER_INVALID_ARGUMENT;
	}
	if (analyzer->state != ANALYZER_ACTIVE) {
		return BPMA_ANALYZER_INVALID_STATE;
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

void bpma_analyzer_destroy(struct bpma_analyzer *analyzer) {
	if (analyzer == NULL) {
		return;
	}

	free(analyzer->frame);
	bpma_spectrum_destroy(analyzer->spectrum);
	free(analyzer);
}
