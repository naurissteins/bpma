#include "analysis/analyzer.h"
#include "analysis/spectrum.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
	TEST_FRAME_SIZE = 2048,
	TEST_HOP_SIZE = 512,
	TEST_FRAME_CAPACITY = 4,
	TEST_INPUT_SIZE = TEST_FRAME_SIZE + 2 * TEST_HOP_SIZE + 123,
	TEST_FIRST_BIN = 1,
	TEST_MAGNITUDE_COUNT = 682,
};

struct spectrum_capture {
	float magnitudes[TEST_FRAME_CAPACITY][TEST_MAGNITUDE_COUNT];
	size_t frame_count;
	size_t first_bin;
	size_t magnitude_count;
	bool overflowed;
};

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("analyzer_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static void capture_spectrum(const float *magnitudes, size_t first_bin,
	size_t magnitude_count, void *context) {
	struct spectrum_capture *capture = context;
	if (first_bin != TEST_FIRST_BIN ||
		magnitude_count != TEST_MAGNITUDE_COUNT ||
		capture->frame_count == TEST_FRAME_CAPACITY) {
		capture->overflowed = true;
		return;
	}

	capture->first_bin = first_bin;
	capture->magnitude_count = magnitude_count;
	memcpy(capture->magnitudes[capture->frame_count], magnitudes,
		magnitude_count * sizeof(*magnitudes));
	++capture->frame_count;
}

static void test_frame_selection(void) {
	static const struct {
		uint32_t sample_rate;
		size_t frame_size;
	} cases[] = {
		{UINT32_C(8000), 256},
		{UINT32_C(16000), 512},
		{UINT32_C(44100), 2048},
		{UINT32_C(48000), 2048},
		{UINT32_C(96000), 4096},
		{UINT32_C(192000), 8192},
	};

	for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]);
		++index) {
		struct bpma_analyzer *analyzer = NULL;
		expect(bpma_analyzer_create(cases[index].sample_rate, NULL,
			       NULL, &analyzer) == BPMA_ANALYZER_OK,
			"supported sample rate was rejected");
		expect(bpma_analyzer_sample_rate(analyzer) ==
				cases[index].sample_rate,
			"stored sample rate did not match");
		expect(bpma_analyzer_frame_size(analyzer) ==
				cases[index].frame_size,
			"selected frame size did not match");
		expect(bpma_analyzer_hop_size(analyzer) ==
				cases[index].frame_size / 4,
			"selected hop size did not match");
		bpma_analyzer_destroy(analyzer);
	}
}

static void fill_input(float *input) {
	for (size_t index = 0; index < TEST_INPUT_SIZE; ++index) {
		input[index] = (float)(index % 101) / 50.0F - 1.0F;
	}
}

static bool capture_all(const float *input, struct spectrum_capture *capture) {
	struct bpma_analyzer *analyzer = NULL;
	if (bpma_analyzer_create(UINT32_C(48000), capture_spectrum, capture,
		    &analyzer) != BPMA_ANALYZER_OK) {
		return false;
	}

	const bool success =
		bpma_analyzer_push(analyzer, input, TEST_INPUT_SIZE) ==
			BPMA_ANALYZER_OK &&
		bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK &&
		bpma_analyzer_frame_count(analyzer) == capture->frame_count;
	bpma_analyzer_destroy(analyzer);
	return success;
}

static bool capture_one_at_a_time(
	const float *input, struct spectrum_capture *capture) {
	struct bpma_analyzer *analyzer = NULL;
	if (bpma_analyzer_create(UINT32_C(48000), capture_spectrum, capture,
		    &analyzer) != BPMA_ANALYZER_OK) {
		return false;
	}

	bool success = true;
	for (size_t index = 0; index < TEST_INPUT_SIZE && success; ++index) {
		success = bpma_analyzer_push(analyzer, &input[index], 1) ==
			  BPMA_ANALYZER_OK;
	}
	success = success &&
		  bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK &&
		  bpma_analyzer_frame_count(analyzer) == capture->frame_count;
	bpma_analyzer_destroy(analyzer);
	return success;
}

static bool capture_irregular(
	const float *input, struct spectrum_capture *capture) {
	static const size_t chunk_sizes[] = {17, 509, 3, 1024, 257};
	struct bpma_analyzer *analyzer = NULL;
	if (bpma_analyzer_create(UINT32_C(48000), capture_spectrum, capture,
		    &analyzer) != BPMA_ANALYZER_OK) {
		return false;
	}

	size_t consumed = 0;
	size_t chunk_index = 0;
	bool success = true;
	while (consumed < TEST_INPUT_SIZE && success) {
		const size_t remaining = TEST_INPUT_SIZE - consumed;
		const size_t requested = chunk_sizes[chunk_index % 5];
		const size_t count =
			requested < remaining ? requested : remaining;
		success = bpma_analyzer_push(analyzer, &input[consumed],
				  count) == BPMA_ANALYZER_OK;
		consumed += count;
		++chunk_index;
	}

	success = success &&
		  bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK &&
		  bpma_analyzer_frame_count(analyzer) == capture->frame_count;
	bpma_analyzer_destroy(analyzer);
	return success;
}

static bool captures_equal(const struct spectrum_capture *left,
	const struct spectrum_capture *right) {
	return left->frame_count == right->frame_count &&
	       left->first_bin == right->first_bin &&
	       left->magnitude_count == right->magnitude_count &&
	       left->overflowed == right->overflowed &&
	       memcmp(left->magnitudes, right->magnitudes,
		       left->frame_count * TEST_MAGNITUDE_COUNT *
			       sizeof(float)) == 0;
}

static bool capture_matches_expected_frames(
	const float *input, const struct spectrum_capture *capture) {
	struct bpma_spectrum *spectrum = NULL;
	const struct bpma_spectrum_config config = {
		.sample_rate = UINT32_C(48000),
		.frame_size = TEST_FRAME_SIZE,
	};
	if (bpma_spectrum_create(&config, &spectrum) != BPMA_SPECTRUM_OK) {
		return false;
	}

	bool matches = true;
	for (size_t frame = 0; frame < capture->frame_count && matches;
		++frame) {
		const float *magnitudes = NULL;
		size_t magnitude_count = 0;
		matches = bpma_spectrum_process(spectrum,
				  &input[frame * TEST_HOP_SIZE],
				  TEST_FRAME_SIZE, &magnitudes,
				  &magnitude_count) == BPMA_SPECTRUM_OK &&
			  magnitude_count == TEST_MAGNITUDE_COUNT &&
			  memcmp(capture->magnitudes[frame], magnitudes,
				  magnitude_count * sizeof(*magnitudes)) == 0;
	}

	bpma_spectrum_destroy(spectrum);
	return matches;
}

static void test_chunk_invariance(void) {
	float input[TEST_INPUT_SIZE] = {0};
	fill_input(input);
	struct spectrum_capture all = {0};
	struct spectrum_capture single = {0};
	struct spectrum_capture irregular = {0};

	expect(capture_all(input, &all), "whole-input capture failed");
	expect(capture_one_at_a_time(input, &single),
		"single-sample capture failed");
	expect(capture_irregular(input, &irregular),
		"irregular capture failed");
	expect(all.frame_count == 3 && !all.overflowed,
		"frame count did not match");
	expect(captures_equal(&all, &single),
		"single-sample chunks changed frames");
	expect(captures_equal(&all, &irregular),
		"irregular chunks changed frames");
	expect(capture_matches_expected_frames(input, &all),
		"overlapping frame spectra did not match");
}

static uint64_t count_frames(size_t input_size) {
	float input[TEST_FRAME_SIZE + TEST_HOP_SIZE] = {0};
	struct bpma_analyzer *analyzer = NULL;
	if (input_size > sizeof(input) / sizeof(input[0]) ||
		bpma_analyzer_create(UINT32_C(48000), NULL, NULL, &analyzer) !=
			BPMA_ANALYZER_OK) {
		return UINT64_MAX;
	}

	if (bpma_analyzer_push(analyzer, input, input_size) !=
			BPMA_ANALYZER_OK ||
		bpma_analyzer_finish(analyzer) != BPMA_ANALYZER_OK) {
		bpma_analyzer_destroy(analyzer);
		return UINT64_MAX;
	}

	const uint64_t frame_count = bpma_analyzer_frame_count(analyzer);
	bpma_analyzer_destroy(analyzer);
	return frame_count;
}

static void test_finalization_boundaries(void) {
	expect(count_frames(TEST_FRAME_SIZE - 1) == UINT64_C(0),
		"short input emitted a frame");
	expect(count_frames(TEST_FRAME_SIZE) == UINT64_C(1),
		"exact frame was not emitted");
	expect(count_frames(TEST_FRAME_SIZE + TEST_HOP_SIZE - 1) == UINT64_C(1),
		"partial hop emitted a frame");
	expect(count_frames(TEST_FRAME_SIZE + TEST_HOP_SIZE) == UINT64_C(2),
		"complete hop was not emitted");
}

static void test_periodicity_finalization_boundary(void) {
	enum {
		PERIODICITY_SAMPLE_COUNT = 256 + 126 * 64,
	};
	float samples[PERIODICITY_SAMPLE_COUNT] = {0};
	struct bpma_analyzer *analyzer = NULL;

	expect(bpma_analyzer_create(UINT32_C(8000), NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_OK,
		"periodicity-boundary analyzer creation failed");
	if (analyzer == NULL) {
		return;
	}
	expect(bpma_analyzer_push(analyzer, samples,
		       sizeof(samples) / sizeof(samples[0])) ==
			BPMA_ANALYZER_OK,
		"periodicity-boundary push failed");
	expect(bpma_analyzer_frame_count(analyzer) == UINT64_C(127),
		"periodicity-boundary frame count was incorrect");
	expect(bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK,
		"maximum-lag overlap failed analyzer finalization");
	bpma_analyzer_destroy(analyzer);
}

static void test_lifecycle_and_arguments(void) {
	struct bpma_analyzer *analyzer = NULL;
	struct bpma_tempo_consensus_result consensus = {0};
	float sample = 0.0F;

	expect(bpma_analyzer_create(UINT32_C(7999), NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_UNSUPPORTED_SAMPLE_RATE,
		"low sample rate was accepted");
	expect(bpma_analyzer_create(UINT32_C(192001), NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_UNSUPPORTED_SAMPLE_RATE,
		"high sample rate was accepted");
	expect(bpma_analyzer_create(UINT32_C(48000), NULL, NULL, NULL) ==
			BPMA_ANALYZER_INVALID_ARGUMENT,
		"null analyzer output was accepted");
	expect(bpma_analyzer_push(NULL, &sample, 1) ==
			BPMA_ANALYZER_INVALID_ARGUMENT,
		"null analyzer push was accepted");
	expect(bpma_analyzer_finish(NULL) == BPMA_ANALYZER_INVALID_ARGUMENT,
		"null analyzer finish was accepted");
	expect(!bpma_analyzer_tempo_consensus(NULL, &consensus),
		"null analyzer exposed tempo consensus");

	expect(bpma_analyzer_create(UINT32_C(48000), NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_OK,
		"lifecycle analyzer creation failed");
	expect(bpma_analyzer_push(analyzer, NULL, 0) == BPMA_ANALYZER_OK,
		"empty push was rejected");
	expect(bpma_analyzer_push(analyzer, NULL, 1) ==
			BPMA_ANALYZER_INVALID_ARGUMENT,
		"null samples were accepted");
	expect(!bpma_analyzer_tempo_consensus(analyzer, &consensus),
		"active analyzer exposed tempo consensus");
	expect(bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK,
		"finish failed");
	expect(bpma_analyzer_tempo_consensus(analyzer, &consensus) &&
			!consensus.valid &&
			!bpma_analyzer_tempo_consensus(analyzer, NULL),
		"finished analyzer did not expose empty tempo consensus");
	expect(bpma_analyzer_push(analyzer, &sample, 1) ==
			BPMA_ANALYZER_INVALID_STATE,
		"push after finish was accepted");
	expect(bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_INVALID_STATE,
		"second finish was accepted");
	bpma_analyzer_destroy(analyzer);
	bpma_analyzer_destroy(NULL);
}

static void test_spectrum_failure(void) {
	float samples[TEST_FRAME_SIZE] = {0};
	samples[1] = NAN;
	struct bpma_analyzer *analyzer = NULL;

	expect(bpma_analyzer_create(UINT32_C(48000), NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_OK,
		"failure analyzer creation failed");
	if (analyzer == NULL) {
		return;
	}

	expect(bpma_analyzer_push(analyzer, samples, TEST_FRAME_SIZE) ==
			BPMA_ANALYZER_ANALYSIS_FAILED,
		"non-finite frame did not fail spectrum analysis");
	expect(bpma_analyzer_frame_count(analyzer) == 0,
		"failed spectrum incremented the frame count");
	expect(bpma_analyzer_push(analyzer, samples, 1) ==
			BPMA_ANALYZER_INVALID_STATE,
		"push after spectrum failure was accepted");
	expect(bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_INVALID_STATE,
		"finish after spectrum failure was accepted");
	bpma_analyzer_destroy(analyzer);
}

int main(void) {
	test_frame_selection();
	test_chunk_invariance();
	test_finalization_boundaries();
	test_periodicity_finalization_boundary();
	test_lifecycle_and_arguments();
	test_spectrum_failure();

	return failures == 0 ? 0 : 1;
}
