#include "analysis/tempo.h"
#include "analysis/tempo_interval.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum {
	TEST_COUNT = 1200,
	TEST_PERIOD = 50,
};

static unsigned int failures;

struct click_pattern {
	size_t phase;
	float scale;
};

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_interval_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static void fill_clicks(float *envelope, struct click_pattern pattern) {
	memset(envelope, 0, TEST_COUNT * sizeof(*envelope));
	for (size_t index = pattern.phase; index < TEST_COUNT;
		index += TEST_PERIOD) {
		envelope[index] = pattern.scale;
	}
}

static float measure(const float *envelope, double lag) {
	float score = NAN;
	if (!bpma_tempo_interval_score(envelope, TEST_COUNT, lag, &score)) {
		return NAN;
	}
	return score;
}

static void test_period_and_subdivision(void) {
	float envelope[TEST_COUNT] = {0};
	fill_clicks(
		envelope, (struct click_pattern){.phase = 13, .scale = 1.0F});
	const float aligned = measure(envelope, TEST_PERIOD);
	const float subdivision = measure(envelope, (double)TEST_PERIOD / 2.0);
	const float neighbor = measure(envelope, TEST_PERIOD - 4);

	expect(isfinite(aligned) && aligned > 0.99F,
		"aligned onset intervals did not produce strong evidence");
	expect(isfinite(subdivision) && subdivision < 0.45F,
		"unsupported subdivision retained excessive evidence");
	expect(isfinite(neighbor) && neighbor < aligned * 0.6F,
		"neighboring interval was insufficiently separated");

	fill_clicks(
		envelope, (struct click_pattern){.phase = 29, .scale = 2.0F});
	expect(fabsf(measure(envelope, TEST_PERIOD) - aligned) < 1.0e-6F,
		"phase or active-event scale changed interval evidence");
}

static void test_missing_onsets(void) {
	float envelope[TEST_COUNT] = {0};
	for (size_t index = 7, event = 0; index < TEST_COUNT;
		index += TEST_PERIOD, ++event) {
		if (event % 3 != 1) {
			envelope[index] = 1.0F;
		}
	}
	expect(measure(envelope, TEST_PERIOD) > 0.50F,
		"longer intervals did not preserve missing-onset evidence");
}

static void test_zero_and_invalid_data(void) {
	float envelope[TEST_COUNT] = {0};
	float score = 1.0F;
	expect(bpma_tempo_interval_score(
		       envelope, TEST_COUNT, TEST_PERIOD, &score) &&
			score == 0.0F,
		"zero envelope did not produce zero interval evidence");
	envelope[4] = NAN;
	expect(!bpma_tempo_interval_score(
		       envelope, TEST_COUNT, TEST_PERIOD, &score),
		"non-finite envelope was accepted");
	envelope[4] = -1.0F;
	expect(!bpma_tempo_interval_score(
		       envelope, TEST_COUNT, TEST_PERIOD, &score),
		"negative envelope was accepted");
	expect(!bpma_tempo_interval_score(
		       NULL, TEST_COUNT, TEST_PERIOD, &score) &&
			!bpma_tempo_interval_score(
				envelope, TEST_COUNT, 0.0, &score) &&
			!bpma_tempo_interval_score(
				envelope, TEST_COUNT, TEST_PERIOD, NULL),
		"invalid arguments were accepted");
}

static void test_tempo_backend_integration(void) {
	float envelope[TEST_COUNT] = {0};
	fill_clicks(
		envelope, (struct click_pattern){.phase = 11, .scale = 1.0F});
	const struct bpma_tempo_config config = {
		.sample_rate = 100,
		.hop_size = 1,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
		.periodicity_method = BPMA_TEMPO_ONSET_INTERVAL,
	};
	struct bpma_tempo *tempo = NULL;
	expect(bpma_tempo_create(&config, &tempo) == BPMA_TEMPO_OK,
		"interval tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	expect(bpma_tempo_score(tempo, envelope, TEST_COUNT) == BPMA_TEMPO_OK,
		"interval tempo scoring failed");
	const struct bpma_tempo_candidate *selected =
		bpma_tempo_selected_candidate(tempo);
	expect(selected != NULL && fabs(selected->bpm - 120.0) < 0.5,
		"interval backend did not select the pulse tempo");
	bpma_tempo_destroy(tempo);
}

int main(void) {
	test_period_and_subdivision();
	test_missing_onsets();
	test_zero_and_invalid_data();
	test_tempo_backend_integration();
	return failures == 0 ? 0 : 1;
}
