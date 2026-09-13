#include "analysis/tempo.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
	TEST_ENVELOPE_RATE = 100,
	TEST_ENVELOPE_COUNT = 1200,
};

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_candidate_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool near(double actual, double expected, double tolerance) {
	return fabs(actual - expected) <= tolerance;
}

static struct bpma_tempo *create_tempo(void) {
	const struct bpma_tempo_config config = {
		.sample_rate = TEST_ENVELOPE_RATE,
		.hop_size = 1,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
	};
	struct bpma_tempo *tempo = NULL;
	if (bpma_tempo_create(&config, &tempo) != BPMA_TEMPO_OK) {
		return NULL;
	}
	return tempo;
}

static const struct bpma_tempo_candidate *checked_candidates(
	const struct bpma_tempo *tempo, size_t *out_count) {
	const struct bpma_tempo_candidate *items =
		bpma_tempo_candidates(tempo, out_count);
	expect(*out_count <= BPMA_TEMPO_MAX_CANDIDATES,
		"candidate count exceeded its fixed bound");
	for (size_t index = 0; index < *out_count; ++index) {
		expect(isfinite(items[index].score) &&
				items[index].score > 0.0F &&
				isfinite(items[index].refined_score) &&
				items[index].refined_score >= -1.0F &&
				items[index].refined_score <= 1.0F &&
				isfinite(items[index].prominence) &&
				items[index].prominence > 0.0F &&
				items[index].prominence <= 1.0F &&
				isfinite(items[index].harmonic_score) &&
				items[index].harmonic_score >= 0.0F &&
				items[index].harmonic_score <= 1.0F &&
				items[index].lag >= 25 &&
				items[index].lag <= 100 &&
				isfinite(items[index].refined_lag) &&
				items[index].refined_lag >= 25.0 &&
				items[index].refined_lag <= 100.0 &&
				isfinite(items[index].bpm) &&
				items[index].bpm >= 60.0 &&
				items[index].bpm <= 240.0,
			"candidate fields were invalid or outside the tempo "
			"grid");
		if (index > 0) {
			expect(items[index - 1].score > items[index].score ||
					(items[index - 1].score ==
							items[index].score &&
						items[index - 1].lag <
							items[index].lag),
				"candidate ranking was not deterministic");
		}
	}
	return items;
}

static const struct bpma_tempo_candidate *candidate_at_lag(
	const struct bpma_tempo *tempo, size_t lag) {
	size_t candidate_count = 0;
	const struct bpma_tempo_candidate *items =
		checked_candidates(tempo, &candidate_count);
	for (size_t index = 0; index < candidate_count; ++index) {
		if (items[index].lag == lag) {
			return &items[index];
		}
	}
	return NULL;
}

static void fill_integer_periodic(float *envelope, size_t period) {
	memset(envelope, 0, TEST_ENVELOPE_COUNT * sizeof(*envelope));
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; index += period) {
		envelope[index] = 1.0F;
	}
}

static void fill_fractional_periodic(float *envelope, double period) {
	static const double two_pi = 6.283185307179586476925286766559;
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; ++index) {
		envelope[index] =
			(float)(0.5 +
				0.5 * cos(two_pi * (double)index / period));
	}
}

static void test_exact_and_fractional_candidates(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();

	expect(tempo != NULL, "candidate tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	fill_fractional_periodic(envelope, 40.0);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"exact candidate scoring failed");
	const struct bpma_tempo_candidate *exact = candidate_at_lag(tempo, 40);
	expect(exact != NULL && fabs(exact->refined_lag - 40.0) < 0.1 &&
			fabs(exact->bpm - 150.0) < 0.4,
		"exact peak refinement drifted beyond tolerance");

	const double expected_lag = 47.4;
	fill_fractional_periodic(envelope, expected_lag);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"fractional candidate scoring failed");
	const struct bpma_tempo_candidate *fractional =
		candidate_at_lag(tempo, 47);
	expect(fractional != NULL &&
			fabs(fractional->refined_lag - expected_lag) <=
				fabs((double)fractional->lag - expected_lag),
		"fractional refinement made the peak less accurate");
	double expected_bpm = 0.0;
	expect(fractional != NULL &&
			bpma_tempo_lag_to_bpm(tempo, expected_lag,
				&expected_bpm) == BPMA_TEMPO_OK &&
			fabs(fractional->bpm - expected_bpm) < 0.1,
		"fractional peak BPM exceeded its tolerance");
	bpma_tempo_destroy(tempo);
}

static void test_edge_and_tied_candidates(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();

	expect(tempo != NULL, "edge candidate tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	fill_fractional_periodic(envelope, 25.0);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"minimum-lag candidate scoring failed");
	const struct bpma_tempo_candidate *fast_edge =
		candidate_at_lag(tempo, 25);
	expect(fast_edge != NULL && near(fast_edge->refined_lag, 25.0, 0.5) &&
			near(fast_edge->bpm, 240.0, 0.5),
		"minimum-lag edge peak refinement drifted");

	fill_fractional_periodic(envelope, 100.0);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"maximum-lag candidate scoring failed");
	const struct bpma_tempo_candidate *slow_edge =
		candidate_at_lag(tempo, 100);
	expect(slow_edge != NULL && near(slow_edge->refined_lag, 100.0, 0.5) &&
			near(slow_edge->bpm, 60.0, 0.5),
		"maximum-lag edge peak refinement drifted");

	fill_fractional_periodic(envelope, 25.1);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"fractional boundary candidate scoring failed");
	const struct bpma_tempo_candidate *fractional_edge =
		candidate_at_lag(tempo, 25);
	expect(fractional_edge != NULL &&
			fabs(fractional_edge->refined_lag - 25.1) < 0.2 &&
			fractional_edge->refined_score > 0.9F,
		"fractional boundary candidate was not refined accurately");

	fill_integer_periodic(envelope, 50);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"tied candidate scoring failed");
	size_t candidate_count = 0;
	const struct bpma_tempo_candidate *items =
		checked_candidates(tempo, &candidate_count);
	expect(candidate_count >= 2 && items[0].score == items[1].score &&
			items[0].lag == 50 && items[1].lag == 100,
		"tied candidates did not use ascending-lag ordering");
	bpma_tempo_destroy(tempo);
}

static void test_flat_curve_has_no_candidate(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();

	expect(tempo != NULL, "flat candidate tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"flat candidate scoring failed");
	size_t candidate_count = 7;
	expect(bpma_tempo_candidates(tempo, &candidate_count) == NULL &&
			candidate_count == 0,
		"flat periodicity curve produced a candidate");
	bpma_tempo_destroy(tempo);
}

static void test_candidate_bound(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	uint32_t state = UINT32_C(0x12345678);
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; ++index) {
		state = state * UINT32_C(1664525) + UINT32_C(1013904223);
		envelope[index] = (float)(state >> 8) / 16777215.0F;
	}
	struct bpma_tempo *tempo = create_tempo();
	expect(tempo != NULL && bpma_tempo_score(tempo, envelope,
					TEST_ENVELOPE_COUNT) == BPMA_TEMPO_OK,
		"bounded candidate scoring failed");
	if (tempo != NULL) {
		size_t candidate_count = 0;
		(void)checked_candidates(tempo, &candidate_count);
		expect(candidate_count == BPMA_TEMPO_MAX_CANDIDATES,
			"candidate set did not retain its fixed maximum");
	}
	bpma_tempo_destroy(tempo);
}

static void test_failed_score_clears_candidates(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();

	expect(tempo != NULL, "candidate lifecycle tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	fill_integer_periodic(envelope, 40);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"candidate lifecycle scoring failed");
	size_t candidate_count = 0;
	expect(bpma_tempo_candidates(tempo, &candidate_count) != NULL &&
			candidate_count > 0 &&
			bpma_tempo_selected_candidate(tempo) != NULL,
		"successful score did not publish candidates");
	envelope[0] = NAN;
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
				BPMA_TEMPO_INVALID_DATA &&
			bpma_tempo_candidates(tempo, &candidate_count) ==
				NULL &&
			candidate_count == 0 &&
			bpma_tempo_selected_candidate(tempo) == NULL,
		"failed score exposed stale candidates");
	bpma_tempo_destroy(tempo);
}

int main(void) {
	test_exact_and_fractional_candidates();
	test_edge_and_tied_candidates();
	test_flat_curve_has_no_candidate();
	test_candidate_bound();
	test_failed_score_clears_candidates();
	return failures == 0 ? 0 : 1;
}
