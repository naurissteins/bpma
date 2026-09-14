#include "analysis/tempo.h"
#include "analysis/tempo_grid.h"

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
	size_t period;
	float scale;
};

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_grid_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static void fill_clicks(float *envelope, struct click_pattern pattern) {
	memset(envelope, 0, TEST_COUNT * sizeof(*envelope));
	for (size_t index = pattern.phase; index < TEST_COUNT;
		index += pattern.period) {
		envelope[index] = pattern.scale;
	}
}

static float measure(const float *envelope, double lag) {
	float score = NAN;
	if (!bpma_tempo_grid_score(envelope, TEST_COUNT, lag, &score)) {
		return NAN;
	}
	return score;
}

static void test_period_and_octaves(void) {
	float envelope[TEST_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .phase = 13,
				      .period = TEST_PERIOD,
				      .scale = 1.0F,
			      });
	const double period = (double)TEST_PERIOD;
	const float aligned = measure(envelope, period);
	const float half_time = measure(envelope, 2.0 * period);
	const float double_time = measure(envelope, 0.5 * period);
	const float neighbor = measure(envelope, period - 4.0);

	expect(isfinite(aligned) && aligned > 0.99F,
		"aligned beat grid did not produce strong occupancy");
	expect(isfinite(half_time) && half_time < aligned * 0.75F,
		"half-time grid explained too many observed events");
	expect(isfinite(double_time) && double_time < aligned * 0.75F,
		"double-time grid ignored too many empty slots");
	expect(isfinite(neighbor) && neighbor < aligned * 0.65F,
		"neighboring grid was insufficiently separated");
}

static void test_phase_scale_and_missing_beats(void) {
	float envelope[TEST_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .phase = 29,
				      .period = TEST_PERIOD,
				      .scale = 2.0F,
			      });
	const float shifted = measure(envelope, TEST_PERIOD);
	fill_clicks(envelope, (struct click_pattern){
				      .phase = 7,
				      .period = TEST_PERIOD,
				      .scale = 1.0F,
			      });
	const float reference = measure(envelope, TEST_PERIOD);
	expect(fabsf(shifted - reference) < 1.0e-6F,
		"phase or active-event scale changed grid occupancy");

	memset(envelope, 0, sizeof(envelope));
	for (size_t index = 7, event = 0; index < TEST_COUNT;
		index += TEST_PERIOD, ++event) {
		if (event % 3 != 1) {
			envelope[index] = 1.0F;
		}
	}
	expect(measure(envelope, TEST_PERIOD) > 0.70F,
		"missing beats removed too much grid evidence");
}

static void test_zero_and_invalid_data(void) {
	float envelope[TEST_COUNT] = {0};
	float score = 1.0F;
	expect(bpma_tempo_grid_score(
		       envelope, TEST_COUNT, TEST_PERIOD, &score) &&
			score == 0.0F,
		"zero envelope did not produce zero grid evidence");
	envelope[4] = NAN;
	expect(!bpma_tempo_grid_score(
		       envelope, TEST_COUNT, TEST_PERIOD, &score),
		"non-finite envelope was accepted");
	envelope[4] = -1.0F;
	expect(!bpma_tempo_grid_score(
		       envelope, TEST_COUNT, TEST_PERIOD, &score),
		"negative envelope was accepted");
	expect(!bpma_tempo_grid_score(NULL, TEST_COUNT, TEST_PERIOD, &score) &&
			!bpma_tempo_grid_score(
				envelope, TEST_COUNT, 0.0, &score) &&
			!bpma_tempo_grid_score(
				envelope, TEST_COUNT, TEST_PERIOD, NULL),
		"invalid arguments were accepted");
}

static void test_tempo_backend_integration(void) {
	float envelope[TEST_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .phase = 11,
				      .period = TEST_PERIOD,
				      .scale = 1.0F,
			      });
	const struct bpma_tempo_config config = {
		.sample_rate = 100,
		.hop_size = 1,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
		.periodicity_method = BPMA_TEMPO_BEAT_GRID,
	};
	struct bpma_tempo *tempo = NULL;
	expect(bpma_tempo_create(&config, &tempo) == BPMA_TEMPO_OK,
		"beat-grid tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	expect(bpma_tempo_score(tempo, envelope, TEST_COUNT) == BPMA_TEMPO_OK,
		"beat-grid tempo scoring failed");
	const struct bpma_tempo_candidate *selected =
		bpma_tempo_selected_candidate(tempo);
	expect(selected != NULL && fabs(selected->bpm - 120.0) < 0.5,
		"beat-grid backend did not select the pulse tempo");
	bpma_tempo_destroy(tempo);
}

int main(void) {
	test_period_and_octaves();
	test_phase_scale_and_missing_beats();
	test_zero_and_invalid_data();
	test_tempo_backend_integration();
	return failures == 0 ? 0 : 1;
}
