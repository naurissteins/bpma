#include "analysis/analyzer.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	TEST_SAMPLE_RATE = 8000,
	TEST_STABLE_SECONDS = 24,
	TEST_CONFLICT_SECONDS = 36,
	TEST_MAXIMUM_SAMPLE_COUNT = TEST_SAMPLE_RATE * TEST_CONFLICT_SECONDS,
};

static const double TEST_PI = 3.14159265358979323846264338327950288;
static unsigned int failures;

struct analysis_capture {
	struct bpma_signal_quality quality;
	struct bpma_tempo_consensus_result consensus;
	struct bpm_result result;
};

struct click_pattern {
	size_t start;
	size_t end;
	size_t period;
	float amplitude;
};

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("analyzer_result_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool analyze(const float *samples, size_t sample_count,
	struct analysis_capture *capture) {
	struct bpma_analyzer *analyzer = NULL;
	if (bpma_analyzer_create(TEST_SAMPLE_RATE, NULL, NULL, &analyzer) !=
		BPMA_ANALYZER_OK) {
		return false;
	}
	const bool success =
		bpma_analyzer_push(analyzer, samples, sample_count) ==
			BPMA_ANALYZER_OK &&
		bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK &&
		bpma_analyzer_signal_quality(analyzer, &capture->quality) &&
		bpma_analyzer_tempo_consensus(analyzer, &capture->consensus) &&
		bpma_analyzer_result(analyzer, &capture->result);
	bpma_analyzer_destroy(analyzer);
	return success;
}

static bool results_equal(
	const struct bpm_result *left, const struct bpm_result *right) {
	return left->valid == right->valid && left->bpm == right->bpm &&
	       left->confidence == right->confidence;
}

static void fill_clicks(float *samples, struct click_pattern pattern) {
	for (size_t index = pattern.start; index + 1 < pattern.end;
		index += pattern.period) {
		samples[index] = pattern.amplitude;
		samples[index + 1] = -0.5F * pattern.amplitude;
	}
}

static void test_nonrhythmic_rejection(float *samples) {
	const size_t count = (size_t)TEST_SAMPLE_RATE * TEST_STABLE_SECONDS;
	struct analysis_capture capture = {0};

	expect(analyze(samples, count, &capture) && !capture.result.valid &&
			capture.result.bpm == 0.0,
		"silence produced a BPM result");
	for (size_t index = 0; index < count; ++index) {
		samples[index] = 0.25F;
	}
	expect(analyze(samples, count, &capture) && !capture.result.valid,
		"DC input produced a BPM result");
	for (size_t index = 0; index < count; ++index) {
		samples[index] =
			(float)sin(2.0 * TEST_PI * 440.0 * (double)index /
				   (double)TEST_SAMPLE_RATE);
	}
	expect(analyze(samples, count, &capture) && !capture.result.valid,
		"steady sine input produced a BPM result");

	uint32_t state = UINT32_C(0x5eed1234);
	for (size_t index = 0; index < count; ++index) {
		state = state * UINT32_C(1664525) + UINT32_C(1013904223);
		const float unit = (float)(state >> 8) / 16777215.0F;
		samples[index] = 0.5F * (2.0F * unit - 1.0F);
	}
	struct analysis_capture repeated = {0};
	expect(analyze(samples, count, &capture) && !capture.result.valid,
		"deterministic noise produced a BPM result");
	expect(analyze(samples, count, &repeated) &&
			results_equal(&capture.result, &repeated.result),
		"noise rejection was not deterministic");
}

static void test_stable_clicks_and_amplitude(float *samples) {
	const size_t count = (size_t)TEST_SAMPLE_RATE * TEST_STABLE_SECONDS;
	const size_t period = TEST_SAMPLE_RATE / 2;
	struct analysis_capture loud = {0};
	struct analysis_capture quiet = {0};

	memset(samples, 0, count * sizeof(*samples));
	fill_clicks(samples, (struct click_pattern){
				     .start = TEST_SAMPLE_RATE / 2,
				     .end = count,
				     .period = period,
				     .amplitude = 1.0F,
			     });
	expect(analyze(samples, count, &loud) && loud.result.valid &&
			isfinite(loud.result.bpm) &&
			fabs(loud.result.bpm - 120.0) < 1.0 &&
			loud.result.confidence >= 0.0F &&
			loud.result.confidence <= 1.0F,
		"stable clicks did not produce a bounded 120 BPM result");

	memset(samples, 0, count * sizeof(*samples));
	fill_clicks(samples, (struct click_pattern){
				     .start = TEST_SAMPLE_RATE / 2,
				     .end = count,
				     .period = period,
				     .amplitude = 0.05F,
			     });
	expect(analyze(samples, count, &quiet) && quiet.result.valid &&
			fabs(quiet.result.bpm - loud.result.bpm) < 0.01 &&
			fabsf(quiet.result.confidence -
				loud.result.confidence) < 0.001F,
		"lower click amplitude changed the result");

	const size_t short_count = (size_t)TEST_SAMPLE_RATE * 10;
	memset(samples, 0, short_count * sizeof(*samples));
	fill_clicks(samples, (struct click_pattern){
				     .start = TEST_SAMPLE_RATE / 2,
				     .end = short_count,
				     .period = period,
				     .amplitude = 1.0F,
			     });
	expect(analyze(samples, short_count, &quiet) && quiet.result.valid &&
			bpma_tempo_classify_relation(120.0, quiet.result.bpm) !=
				BPMA_TEMPO_UNRELATED &&
			quiet.consensus.used_global_fallback,
		"strong ten-second clicks did not use the global fallback");
}

static void test_insufficient_and_weak_rhythm(float *samples) {
	const size_t short_count = (size_t)TEST_SAMPLE_RATE * 7;
	struct analysis_capture capture = {0};
	memset(samples, 0, short_count * sizeof(*samples));
	fill_clicks(samples, (struct click_pattern){
				     .start = TEST_SAMPLE_RATE / 2,
				     .end = short_count,
				     .period = TEST_SAMPLE_RATE / 2,
				     .amplitude = 1.0F,
			     });
	expect(analyze(samples, short_count, &capture) && !capture.result.valid,
		"too-short click track produced a BPM result");

	const size_t count = (size_t)TEST_SAMPLE_RATE * TEST_STABLE_SECONDS;
	static const size_t click_seconds[] = {1, 3, 6, 10, 15, 21};
	memset(samples, 0, count * sizeof(*samples));
	for (size_t index = 0;
		index < sizeof(click_seconds) / sizeof(click_seconds[0]);
		++index) {
		const size_t sample = click_seconds[index] * TEST_SAMPLE_RATE;
		samples[sample] = 1.0F;
	}
	expect(analyze(samples, count, &capture) && !capture.result.valid,
		"weak irregular rhythm produced a BPM result");
}

static void test_conflicting_regions(float *samples) {
	const size_t count = (size_t)TEST_SAMPLE_RATE * TEST_CONFLICT_SECONDS;
	const size_t split = count / 2;
	struct analysis_capture stable = {0};
	struct analysis_capture conflict = {0};

	memset(samples, 0, count * sizeof(*samples));
	fill_clicks(samples, (struct click_pattern){
				     .start = TEST_SAMPLE_RATE / 2,
				     .end = count,
				     .period = TEST_SAMPLE_RATE / 2,
				     .amplitude = 1.0F,
			     });
	expect(analyze(samples, count, &stable) && stable.result.valid,
		"long stable reference failed");
	memset(samples, 0, count * sizeof(*samples));
	fill_clicks(samples, (struct click_pattern){
				     .start = TEST_SAMPLE_RATE / 2,
				     .end = split,
				     .period = TEST_SAMPLE_RATE / 2,
				     .amplitude = 1.0F,
			     });
	fill_clicks(samples, (struct click_pattern){
				     .start = split,
				     .end = count,
				     .period = TEST_SAMPLE_RATE * 2 / 5,
				     .amplitude = 1.0F,
			     });
	expect(analyze(samples, count, &conflict) && !conflict.result.valid &&
			conflict.consensus.agreement < 0.65F &&
			stable.result.confidence > conflict.result.confidence,
		"conflicting 120/150 BPM regions produced false certainty");
}

static void test_result_accessor(void) {
	struct bpma_analyzer *analyzer = NULL;
	struct bpm_result result = {0};
	expect(bpma_analyzer_create(TEST_SAMPLE_RATE, NULL, NULL, &analyzer) ==
			BPMA_ANALYZER_OK,
		"result-accessor analyzer creation failed");
	expect(analyzer != NULL && !bpma_analyzer_result(analyzer, &result) &&
			!bpma_analyzer_result(analyzer, NULL) &&
			!bpma_analyzer_result(NULL, &result),
		"unfinished or null analyzer exposed a result");
	bpma_analyzer_destroy(analyzer);
}

int main(void) {
	float *samples = calloc(TEST_MAXIMUM_SAMPLE_COUNT, sizeof(*samples));
	if (samples == NULL) {
		fputs("analyzer_result_test: allocation failed\n", stderr);
		return 1;
	}
	test_nonrhythmic_rejection(samples);
	test_stable_clicks_and_amplitude(samples);
	test_insufficient_and_weak_rhythm(samples);
	test_conflicting_regions(samples);
	test_result_accessor();
	free(samples);
	return failures == 0 ? 0 : 1;
}
