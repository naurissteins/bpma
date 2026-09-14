#include "analysis/tempo.h"
#include "analysis/tempo_harmonic.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
	TEST_ENVELOPE_RATE = 120,
	TEST_ENVELOPE_COUNT = 1440,
};

static unsigned int failures;

struct alternating_pattern {
	size_t subdivision;
	float quiet_strength;
};

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_harmonic_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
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

static float periodicity_at_lag(const struct bpma_tempo *tempo, size_t lag) {
	size_t first_lag = 0;
	size_t score_count = 0;
	const float *scores =
		bpma_tempo_periodicity(tempo, &first_lag, &score_count);
	if (scores == NULL || lag < first_lag ||
		lag - first_lag >= score_count) {
		return NAN;
	}
	return scores[lag - first_lag];
}

static const char *relation_name(enum bpma_tempo_relation relation) {
	switch (relation) {
	case BPMA_TEMPO_HALF_TIME:
		return "half-time";
	case BPMA_TEMPO_SAME_TIME:
		return "same-time";
	case BPMA_TEMPO_DOUBLE_TIME:
		return "double-time";
	case BPMA_TEMPO_UNRELATED:
		return "unrelated";
	}
	return "invalid";
}

static void expect_selected(struct bpma_tempo *tempo, double expected_bpm,
	size_t expected_lag, const char *pattern) {
	const struct bpma_tempo_candidate *selected =
		bpma_tempo_selected_candidate(tempo);
	if (selected != NULL && selected->lag == expected_lag &&
		fabs(selected->bpm - expected_bpm) < 1.0) {
		return;
	}

	const enum bpma_tempo_relation relation =
		selected == NULL ? BPMA_TEMPO_UNRELATED
				 : bpma_tempo_classify_relation(
					   expected_bpm, selected->bpm);
	fprintf(stderr,
		"tempo_harmonic_test: %s selected %s instead of %.1f BPM\n",
		pattern, relation_name(relation), expected_bpm);
	++failures;
}

static void fill_clicks(float *envelope, size_t period) {
	memset(envelope, 0, TEST_ENVELOPE_COUNT * sizeof(*envelope));
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; index += period) {
		envelope[index] = 1.0F;
	}
}

static void fill_alternating(
	float *envelope, struct alternating_pattern pattern) {
	memset(envelope, 0, TEST_ENVELOPE_COUNT * sizeof(*envelope));
	size_t onset = 0;
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT;
		index += pattern.subdivision) {
		envelope[index] =
			onset % 2 == 0 ? 1.0F : pattern.quiet_strength;
		++onset;
	}
}

static void fill_missing_beats(float *envelope, size_t period) {
	memset(envelope, 0, TEST_ENVELOPE_COUNT * sizeof(*envelope));
	size_t beat = 0;
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; index += period) {
		if (beat % 5 != 4) {
			envelope[index] = 1.0F;
		}
		++beat;
	}
}

static void test_relation_classification(void) {
	expect(bpma_tempo_classify_relation(120.0, 60.0) ==
				BPMA_TEMPO_HALF_TIME &&
			bpma_tempo_classify_relation(120.0, 122.0) ==
				BPMA_TEMPO_SAME_TIME &&
			bpma_tempo_classify_relation(120.0, 235.0) ==
				BPMA_TEMPO_DOUBLE_TIME &&
			bpma_tempo_classify_relation(120.0, 90.0) ==
				BPMA_TEMPO_UNRELATED,
		"tempo relations were classified incorrectly");
	expect(bpma_tempo_classify_relation(NAN, 120.0) ==
				BPMA_TEMPO_UNRELATED &&
			bpma_tempo_classify_relation(120.0, INFINITY) ==
				BPMA_TEMPO_UNRELATED &&
			bpma_tempo_classify_relation(0.0, 120.0) ==
				BPMA_TEMPO_UNRELATED,
		"invalid tempos produced a harmonic relation");
}

static void test_every_second_beat_accents(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();
	expect(tempo != NULL, "accent tempo creation failed");
	if (tempo == NULL) {
		return;
	}

	fill_alternating(envelope, (struct alternating_pattern){
					   .subdivision = 30,
					   .quiet_strength = 0.35F,
				   });
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"accented beat scoring failed");
	expect_selected(tempo, 120.0, 60, "every-second-beat accents");

	size_t candidate_count = 0;
	const struct bpma_tempo_candidate *candidates =
		bpma_tempo_candidates(tempo, &candidate_count);
	bool saw_half = false;
	bool saw_double = false;
	for (size_t index = 0; index < candidate_count; ++index) {
		expect(candidates[index].score ==
				periodicity_at_lag(
					tempo, candidates[index].lag),
			"harmonic ranking changed a raw candidate score");
		expect(isfinite(candidates[index].harmonic_score) &&
				candidates[index].harmonic_score >= 0.0F &&
				candidates[index].harmonic_score <= 1.0F,
			"harmonic score was invalid");
		saw_half = saw_half || candidates[index].relation_to_selected ==
					       BPMA_TEMPO_HALF_TIME;
		saw_double =
			saw_double || candidates[index].relation_to_selected ==
					      BPMA_TEMPO_DOUBLE_TIME;
	}
	expect(candidates != NULL && saw_half && saw_double,
		"octave-related candidates were not identified");
	bpma_tempo_destroy(tempo);
}

static void test_subdivisions_and_amplitude_stability(void) {
	static const float quiet_strengths[] = {0.34F, 0.35F, 0.36F};
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();
	expect(tempo != NULL, "subdivision tempo creation failed");
	if (tempo == NULL) {
		return;
	}

	for (size_t index = 0;
		index < sizeof(quiet_strengths) / sizeof(quiet_strengths[0]);
		++index) {
		fill_alternating(envelope,
			(struct alternating_pattern){
				.subdivision = 40,
				.quiet_strength = quiet_strengths[index],
			});
		expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
				BPMA_TEMPO_OK,
			"subdivision scoring failed");
		expect_selected(tempo, 90.0, 80, "subdivision pattern");
	}
	bpma_tempo_destroy(tempo);
}

static void test_missing_beats(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();
	expect(tempo != NULL, "missing-beat tempo creation failed");
	if (tempo == NULL) {
		return;
	}

	fill_missing_beats(envelope, 40);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"missing-beat scoring failed");
	expect_selected(tempo, 180.0, 40, "missing beats");
	bpma_tempo_destroy(tempo);
}

static void test_strong_evidence_overrides_prior(void) {
	static const struct {
		size_t period;
		double bpm;
	} cases[] = {
		{90, 80.0},
		{40, 180.0},
	};
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();
	expect(tempo != NULL, "tempo-prior test creation failed");
	if (tempo == NULL) {
		return;
	}

	for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]);
		++index) {
		fill_clicks(envelope, cases[index].period);
		expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
				BPMA_TEMPO_OK,
			"off-center tempo scoring failed");
		expect_selected(tempo, cases[index].bpm, cases[index].period,
			"off-center click train");
	}
	bpma_tempo_destroy(tempo);
}

static void test_weak_fast_candidate_uses_prior(void) {
	enum { FIRST_LAG = 30, SCORE_COUNT = 70 };
	float scores[SCORE_COUNT] = {0};
	struct bpma_tempo_candidate candidates[] = {
		{
			.refined_score = 0.68F,
			.score = 0.68F,
			.lag = 65,
			.refined_lag = 65.0,
			.bpm = 110.0,
		},
		{
			.refined_score = 0.55F,
			.score = 0.55F,
			.lag = 33,
			.refined_lag = 32.5,
			.bpm = 220.0,
		},
	};
	scores[65 - FIRST_LAG] = 0.68F;
	scores[33 - FIRST_LAG] = 0.55F;
	size_t selected = 9;

	expect(bpma_tempo_rank_harmonics(scores, FIRST_LAG, SCORE_COUNT,
		       candidates, 2, false, &selected) &&
			selected == 0 &&
			candidates[1].harmonic_score >
				candidates[0].harmonic_score,
		"weak fast candidate did not use the tempo prior");

	candidates[0].refined_score = 0.90F;
	candidates[0].score = 0.90F;
	candidates[1].refined_score = 0.85F;
	candidates[1].score = 0.85F;
	scores[65 - FIRST_LAG] = 0.90F;
	scores[33 - FIRST_LAG] = 0.85F;
	expect(bpma_tempo_rank_harmonics(scores, FIRST_LAG, SCORE_COUNT,
		       candidates, 2, false, &selected) &&
			selected == 1,
		"strong fast candidate was overridden by the tempo prior");
}

static void test_empty_selection(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo();
	expect(tempo != NULL &&
			bpma_tempo_score(tempo, envelope,
				TEST_ENVELOPE_COUNT) == BPMA_TEMPO_OK &&
			bpma_tempo_selected_candidate(tempo) == NULL &&
			bpma_tempo_selected_candidate(NULL) == NULL,
		"flat or null tempo produced a selection");
	bpma_tempo_destroy(tempo);
}

int main(void) {
	test_relation_classification();
	test_every_second_beat_accents();
	test_subdivisions_and_amplitude_stability();
	test_missing_beats();
	test_strong_evidence_overrides_prior();
	test_weak_fast_candidate_uses_prior();
	test_empty_selection();
	return failures == 0 ? 0 : 1;
}
