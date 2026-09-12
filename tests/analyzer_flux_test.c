#include "analysis/analyzer.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	TEST_SAMPLE_RATE = 48000,
	TEST_FRAME_SIZE = 2048,
	TEST_HOP_SIZE = 512,
	TEST_SAMPLE_COUNT = TEST_FRAME_SIZE + 12 * TEST_HOP_SIZE,
	TEST_ENVELOPE_CAPACITY = 13,
};

static const double TEST_PI = 3.14159265358979323846264338327950288;

struct flux_capture {
	float values[TEST_ENVELOPE_CAPACITY];
	float conditioned[TEST_ENVELOPE_CAPACITY];
	size_t count;
	struct bpma_signal_quality quality;
};

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("analyzer_flux_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool analyze(const float *samples, const size_t *chunk_sizes,
	size_t chunk_count, struct flux_capture *capture) {
	struct bpma_analyzer *analyzer = NULL;
	if (bpma_analyzer_create(TEST_SAMPLE_RATE, NULL, NULL, &analyzer) !=
		BPMA_ANALYZER_OK) {
		return false;
	}

	size_t consumed = 0;
	size_t chunk_index = 0;
	bool success = true;
	while (consumed < TEST_SAMPLE_COUNT && success) {
		const size_t remaining = TEST_SAMPLE_COUNT - consumed;
		const size_t requested = chunk_sizes[chunk_index % chunk_count];
		const size_t count =
			requested < remaining ? requested : remaining;
		success = bpma_analyzer_push(analyzer, &samples[consumed],
				  count) == BPMA_ANALYZER_OK;
		consumed += count;
		++chunk_index;
	}
	success = success && bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK;

	size_t envelope_count = 0;
	const float *envelope =
		bpma_analyzer_raw_flux_envelope(analyzer, &envelope_count);
	if (envelope_count > TEST_ENVELOPE_CAPACITY ||
		(envelope == NULL && envelope_count > 0)) {
		success = false;
	} else if (success && envelope != NULL) {
		memcpy(capture->values, envelope,
			envelope_count * sizeof(*envelope));
		capture->count = envelope_count;
		success = bpma_analyzer_frame_count(analyzer) == envelope_count;
	} else if (success) {
		capture->count = 0;
		success = bpma_analyzer_frame_count(analyzer) == 0;
	}
	if (success) {
		size_t conditioned_count = 0;
		const float *conditioned =
			bpma_analyzer_conditioned_onset_envelope(
				analyzer, &conditioned_count);
		if (conditioned_count != envelope_count ||
			(conditioned == NULL && conditioned_count > 0)) {
			success = false;
		} else if (conditioned != NULL) {
			memcpy(capture->conditioned, conditioned,
				conditioned_count * sizeof(*conditioned));
		}
	}
	if (success) {
		success = bpma_analyzer_signal_quality(
			analyzer, &capture->quality);
	}

	bpma_analyzer_destroy(analyzer);
	return success;
}

static size_t maximum_index(const struct flux_capture *capture) {
	size_t maximum = 0;
	for (size_t index = 1; index < capture->count; ++index) {
		if (capture->values[index] > capture->values[maximum]) {
			maximum = index;
		}
	}
	return maximum;
}

static void test_stationary_tone(void) {
	float samples[TEST_SAMPLE_COUNT] = {0};
	const size_t one_chunk[] = {TEST_SAMPLE_COUNT};
	struct flux_capture capture = {0};

	for (size_t index = 0; index < TEST_SAMPLE_COUNT; ++index) {
		samples[index] =
			(float)sin(2.0 * TEST_PI * 440.0 * (double)index /
				   (double)TEST_SAMPLE_RATE);
	}

	expect(analyze(samples, one_chunk, 1, &capture),
		"stationary-tone analysis failed");
	expect(capture.count == TEST_ENVELOPE_CAPACITY,
		"stationary-tone envelope count changed");
	expect(capture.values[0] == 0.0F,
		"first stationary spectrum manufactured an onset");
	for (size_t index = 1; index < capture.count; ++index) {
		expect(isfinite(capture.values[index]) &&
				capture.values[index] < 1.0e-5F,
			"stationary tone did not settle near zero");
		expect(isfinite(capture.conditioned[index]) &&
				capture.conditioned[index] >= 0.0F,
			"stationary tone produced invalid conditioned flux");
	}
	expect(!capture.quality.usable,
		"short stationary tone was marked usable");
}

static void test_isolated_transient_and_scaling(void) {
	float quiet[TEST_SAMPLE_COUNT] = {0};
	float loud[TEST_SAMPLE_COUNT] = {0};
	const size_t one_chunk[] = {TEST_SAMPLE_COUNT};
	struct flux_capture quiet_capture = {0};
	struct flux_capture loud_capture = {0};
	quiet[(size_t)4 * TEST_HOP_SIZE] = 0.25F;
	loud[(size_t)4 * TEST_HOP_SIZE] = 1.0F;

	expect(analyze(quiet, one_chunk, 1, &quiet_capture),
		"quiet transient analysis failed");
	expect(analyze(loud, one_chunk, 1, &loud_capture),
		"loud transient analysis failed");
	expect(maximum_index(&quiet_capture) == 2 &&
			maximum_index(&loud_capture) == 2,
		"transient peak moved from its expected hop");
	expect(loud_capture.values[2] > quiet_capture.values[2] &&
			quiet_capture.values[2] > 0.0F,
		"transient amplitude did not scale flux strength");

	for (size_t index = 0; index < quiet_capture.count; ++index) {
		expect((quiet_capture.values[index] > 0.0F) ==
				(loud_capture.values[index] > 0.0F),
			"amplitude scaling moved onset timing");
		expect(fabsf(quiet_capture.conditioned[index] -
			       loud_capture.conditioned[index]) < 1.0e-4F,
			"amplitude scaling changed conditioned flux");
	}
}

static void test_click_train(void) {
	float samples[TEST_SAMPLE_COUNT] = {0};
	const size_t one_chunk[] = {TEST_SAMPLE_COUNT};
	const size_t expected_peaks[] = {2, 6, 10};
	struct flux_capture capture = {0};

	for (size_t click = 1; click <= 3; ++click) {
		samples[click * 4 * TEST_HOP_SIZE] = 1.0F;
	}
	expect(analyze(samples, one_chunk, 1, &capture),
		"click-train analysis failed");
	expect(!capture.quality.usable &&
			capture.quality.active_onset_count == 3,
		"short click train was qualified incorrectly");
	for (size_t peak = 0; peak < 3; ++peak) {
		const size_t index = expected_peaks[peak];
		expect(capture.values[index] > capture.values[index - 1] &&
				capture.values[index] >
					capture.values[index + 1],
			"click did not peak at its expected hop");
	}
}

static void test_chunk_invariance(void) {
	float samples[TEST_SAMPLE_COUNT] = {0};
	const size_t one_chunk[] = {TEST_SAMPLE_COUNT};
	const size_t single_samples[] = {1};
	const size_t irregular[] = {17, 509, 3, 1024, 257};
	struct flux_capture whole = {0};
	struct flux_capture single = {0};
	struct flux_capture mixed = {0};

	for (size_t click = 1; click <= 3; ++click) {
		samples[click * 4 * TEST_HOP_SIZE] = (float)click / 3.0F;
	}
	expect(analyze(samples, one_chunk, 1, &whole),
		"whole-input flux analysis failed");
	expect(analyze(samples, single_samples, 1, &single),
		"single-sample flux analysis failed");
	expect(analyze(samples, irregular, 5, &mixed),
		"irregular flux analysis failed");
	expect(whole.count == single.count &&
			memcmp(whole.values, single.values,
				whole.count * sizeof(*whole.values)) == 0,
		"single-sample chunks changed the envelope");
	expect(whole.count == mixed.count &&
			memcmp(whole.values, mixed.values,
				whole.count * sizeof(*whole.values)) == 0,
		"irregular chunks changed the envelope");
	expect(memcmp(whole.conditioned, single.conditioned,
		       whole.count * sizeof(*whole.conditioned)) == 0,
		"single-sample chunks changed conditioned flux");
	expect(memcmp(whole.conditioned, mixed.conditioned,
		       whole.count * sizeof(*whole.conditioned)) == 0,
		"irregular chunks changed conditioned flux");
	expect(whole.quality.analyzed_duration_seconds ==
				single.quality.analyzed_duration_seconds &&
			whole.quality.analyzed_duration_seconds ==
				mixed.quality.analyzed_duration_seconds &&
			whole.quality.active_onset_count ==
				single.quality.active_onset_count &&
			whole.quality.active_onset_count ==
				mixed.quality.active_onset_count,
		"chunking changed signal-quality evidence");
}

static void test_analyzer_envelope_bound(void) {
	struct bpma_analyzer *analyzer = NULL;
	struct bpma_signal_quality quality = {0};
	size_t count = 7;

	expect(bpma_analyzer_create(TEST_SAMPLE_RATE, NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_OK,
		"bounded analyzer creation failed");
	if (analyzer == NULL) {
		return;
	}
	expect(bpma_analyzer_maximum_envelope_count(analyzer) == 2025000,
		"six-hour envelope bound was calculated incorrectly");
	expect(bpma_analyzer_raw_flux_envelope(analyzer, &count) == NULL &&
			count == 0,
		"empty analyzer exposed a nonempty envelope");
	expect(bpma_analyzer_conditioned_onset_envelope(analyzer, &count) ==
				NULL &&
			count == 0 &&
			!bpma_analyzer_signal_quality(analyzer, &quality),
		"active analyzer exposed finalized conditioning");
	expect(bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK,
		"empty analyzer finalization failed");
	expect(bpma_analyzer_conditioned_onset_envelope(analyzer, &count) ==
				NULL &&
			count == 0 &&
			bpma_analyzer_signal_quality(analyzer, &quality) &&
			!quality.usable,
		"empty analyzer was not finalized as unusable");
	bpma_analyzer_destroy(analyzer);
	analyzer = NULL;

	expect(bpma_analyzer_raw_flux_envelope(NULL, &count) == NULL &&
			count == 0,
		"null analyzer exposed envelope storage");
	expect(bpma_analyzer_raw_flux_envelope(NULL, NULL) == NULL,
		"null envelope count was accepted");
	expect(bpma_analyzer_conditioned_onset_envelope(NULL, &count) == NULL &&
			count == 0,
		"null analyzer exposed conditioned storage");
	expect(!bpma_analyzer_signal_quality(NULL, &quality) &&
			!bpma_analyzer_signal_quality(analyzer, NULL),
		"null signal-quality arguments were accepted");
	expect(bpma_analyzer_maximum_envelope_count(NULL) == 0,
		"null analyzer exposed an envelope bound");
}

int main(void) {
	test_stationary_tone();
	test_isolated_transient_and_scaling();
	test_click_train();
	test_chunk_invariance();
	test_analyzer_envelope_bound();

	return failures == 0 ? 0 : 1;
}
