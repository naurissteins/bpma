#include "analysis/tempo.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	TEST_ENVELOPE_RATE = 100,
	TEST_ENVELOPE_COUNT = 1200,
	TEST_MAXIMUM_ENVELOPE_COUNT_48KHZ = 2025000,
};

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool near(double actual, double expected, double tolerance) {
	return fabs(actual - expected) <= tolerance;
}

static struct bpma_tempo *create_tempo(uint32_t sample_rate, size_t hop_size,
	double minimum_bpm, double maximum_bpm) {
	const struct bpma_tempo_config config = {
		.sample_rate = sample_rate,
		.hop_size = hop_size,
		.minimum_bpm = minimum_bpm,
		.maximum_bpm = maximum_bpm,
	};
	struct bpma_tempo *tempo = NULL;
	if (bpma_tempo_create(&config, &tempo) != BPMA_TEMPO_OK) {
		return NULL;
	}
	return tempo;
}

static float score_at_lag(const struct bpma_tempo *tempo, size_t lag) {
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

static void test_exact_rate_and_lag_bounds(void) {
	struct bpma_tempo *tempo = create_tempo(UINT32_C(44100), 512,
		BPMA_TEMPO_DEFAULT_MINIMUM_BPM, BPMA_TEMPO_DEFAULT_MAXIMUM_BPM);
	struct bpma_tempo_grid grid = {0};

	expect(tempo != NULL, "default tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	expect(bpma_tempo_grid(tempo, &grid), "tempo grid was unavailable");
	expect(grid.envelope_rate_numerator == UINT32_C(44100) &&
			grid.envelope_rate_denominator == 512,
		"envelope rate was not retained as an exact ratio");
	expect(grid.minimum_lag == 22 && grid.maximum_lag == 86,
		"inclusive default lag bounds were incorrect");

	double fastest_bpm = 0.0;
	double slowest_bpm = 0.0;
	expect(bpma_tempo_lag_to_bpm(tempo, (double)grid.minimum_lag,
		       &fastest_bpm) == BPMA_TEMPO_OK &&
			fastest_bpm <= (double)BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
		"minimum lag exceeded the maximum BPM");
	expect(bpma_tempo_lag_to_bpm(tempo, (double)grid.maximum_lag,
		       &slowest_bpm) == BPMA_TEMPO_OK &&
			slowest_bpm >= (double)BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		"maximum lag fell below the minimum BPM");
	bpma_tempo_destroy(tempo);
}

static void test_bpm_lag_round_trips(void) {
	static const double bpms[] = {60.0, 72.5, 120.0, 173.25, 240.0};
	struct bpma_tempo *tempo = create_tempo(TEST_ENVELOPE_RATE, 1,
		BPMA_TEMPO_DEFAULT_MINIMUM_BPM, BPMA_TEMPO_DEFAULT_MAXIMUM_BPM);

	expect(tempo != NULL, "round-trip tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	for (size_t index = 0; index < sizeof(bpms) / sizeof(bpms[0]);
		++index) {
		double lag = 0.0;
		double round_trip = 0.0;
		expect(bpma_tempo_bpm_to_lag(tempo, bpms[index], &lag) ==
					BPMA_TEMPO_OK &&
				bpma_tempo_lag_to_bpm(tempo, lag,
					&round_trip) == BPMA_TEMPO_OK &&
				near(round_trip, bpms[index], 1.0e-12),
			"BPM/lag round trip exceeded tolerance");
	}
	bpma_tempo_destroy(tempo);
}

static void fill_periodic(float *envelope, size_t period) {
	memset(envelope, 0, TEST_ENVELOPE_COUNT * sizeof(*envelope));
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; index += period) {
		envelope[index] = 1.0F;
	}
}

static void test_periodic_envelopes_across_range(void) {
	static const size_t periods[] = {25, 33, 50, 75, 100};
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo(TEST_ENVELOPE_RATE, 1,
		BPMA_TEMPO_DEFAULT_MINIMUM_BPM, BPMA_TEMPO_DEFAULT_MAXIMUM_BPM);

	expect(tempo != NULL, "periodicity tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	for (size_t index = 0; index < sizeof(periods) / sizeof(periods[0]);
		++index) {
		fill_periodic(envelope, periods[index]);
		expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
				BPMA_TEMPO_OK,
			"periodic envelope scoring failed");
		expect(near(score_at_lag(tempo, periods[index]), 1.0, 1.0e-6),
			"expected periodic lag did not reach unit correlation");
	}
	bpma_tempo_destroy(tempo);
}

static void test_harmonics_and_overlap_normalization(void) {
	float envelope[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo(TEST_ENVELOPE_RATE, 1,
		BPMA_TEMPO_DEFAULT_MINIMUM_BPM, BPMA_TEMPO_DEFAULT_MAXIMUM_BPM);

	expect(tempo != NULL, "harmonic tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	fill_periodic(envelope, 50);
	expect(bpma_tempo_score(tempo, envelope, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"harmonic envelope scoring failed");
	expect(near(score_at_lag(tempo, 50), 1.0, 1.0e-6) &&
			near(score_at_lag(tempo, 100), 1.0, 1.0e-6),
		"different overlap lengths changed related periodic peaks");
	bpma_tempo_destroy(tempo);
}

static void test_silence_constant_and_edge_overlap(void) {
	float silence[TEST_ENVELOPE_COUNT] = {0};
	float constant[TEST_ENVELOPE_COUNT] = {0};
	struct bpma_tempo *tempo = create_tempo(TEST_ENVELOPE_RATE, 1,
		BPMA_TEMPO_DEFAULT_MINIMUM_BPM, BPMA_TEMPO_DEFAULT_MAXIMUM_BPM);

	expect(tempo != NULL, "zero-variance tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	for (size_t index = 0; index < TEST_ENVELOPE_COUNT; ++index) {
		constant[index] = 0.1F;
	}
	expect(bpma_tempo_score(tempo, silence, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"silence scoring failed");
	for (size_t lag = 25; lag <= 100; ++lag) {
		expect(score_at_lag(tempo, lag) == 0.0F,
			"silence produced a nonzero periodicity score");
	}
	expect(bpma_tempo_score(tempo, constant, TEST_ENVELOPE_COUNT) ==
			BPMA_TEMPO_OK,
		"constant-envelope scoring failed");
	for (size_t lag = 25; lag <= 100; ++lag) {
		expect(score_at_lag(tempo, lag) == 0.0F,
			"zero variance produced a nonzero periodicity score");
	}

	const float shortest[] = {0.0F, 1.0F, 0.0F, 1.0F};
	struct bpma_tempo *edge_tempo = create_tempo(2, 1, 60.0, 120.0);
	expect(edge_tempo != NULL &&
			bpma_tempo_score(edge_tempo, shortest,
				sizeof(shortest) / sizeof(shortest[0])) ==
				BPMA_TEMPO_OK &&
			isfinite(score_at_lag(edge_tempo, 2)),
		"maximum lag did not safely score its two-value overlap");
	bpma_tempo_destroy(edge_tempo);
	bpma_tempo_destroy(tempo);
}

static void test_invalid_and_insufficient_data(void) {
	const struct bpma_tempo_config valid_config = {
		.sample_rate = TEST_ENVELOPE_RATE,
		.hop_size = 1,
		.minimum_bpm = 60.0,
		.maximum_bpm = 240.0,
	};
	const struct bpma_tempo_config invalid_config = {
		.sample_rate = TEST_ENVELOPE_RATE,
		.hop_size = 1,
		.minimum_bpm = 240.0,
		.maximum_bpm = 60.0,
	};
	const struct bpma_tempo_config invalid_method_config = {
		.sample_rate = TEST_ENVELOPE_RATE,
		.hop_size = 1,
		.minimum_bpm = 60.0,
		.maximum_bpm = 240.0,
		.periodicity_method = BPMA_TEMPO_PERIODICITY_METHOD_COUNT,
	};
	float too_short[101] = {0};
	float invalid[102] = {0};
	struct bpma_tempo *tempo = NULL;
	size_t first_lag = 7;
	size_t score_count = 7;

	expect(bpma_tempo_create(NULL, &tempo) == BPMA_TEMPO_INVALID_ARGUMENT &&
			bpma_tempo_create(&valid_config, NULL) ==
				BPMA_TEMPO_INVALID_ARGUMENT,
		"null creation arguments were accepted");
	expect(bpma_tempo_create(&invalid_config, &tempo) ==
			BPMA_TEMPO_UNSUPPORTED_CONFIGURATION,
		"reversed BPM range was accepted");
	expect(bpma_tempo_create(&invalid_method_config, &tempo) ==
			BPMA_TEMPO_UNSUPPORTED_CONFIGURATION,
		"unknown periodicity method was accepted");
	expect(bpma_tempo_create(&valid_config, &tempo) == BPMA_TEMPO_OK,
		"invalid-data tempo creation failed");
	if (tempo == NULL) {
		return;
	}
	expect(bpma_tempo_score(tempo, too_short,
		       sizeof(too_short) / sizeof(too_short[0])) ==
			BPMA_TEMPO_INSUFFICIENT_DATA,
		"one-value maximum-lag overlap was accepted");
	expect(bpma_tempo_periodicity(tempo, &first_lag, &score_count) ==
				NULL &&
			first_lag == 0 && score_count == 0,
		"insufficient scoring exposed stale scores");
	size_t candidate_count = 7;
	expect(bpma_tempo_candidates(tempo, &candidate_count) == NULL &&
			candidate_count == 0,
		"insufficient scoring exposed stale candidates");
	invalid[0] = NAN;
	expect(bpma_tempo_score(
		       tempo, invalid, sizeof(invalid) / sizeof(invalid[0])) ==
			BPMA_TEMPO_INVALID_DATA,
		"non-finite envelope was accepted");
	invalid[0] = -1.0F;
	expect(bpma_tempo_score(
		       tempo, invalid, sizeof(invalid) / sizeof(invalid[0])) ==
			BPMA_TEMPO_INVALID_DATA,
		"negative conditioned value was accepted");
	expect(bpma_tempo_score(
		       NULL, invalid, sizeof(invalid) / sizeof(invalid[0])) ==
				BPMA_TEMPO_INVALID_ARGUMENT &&
			bpma_tempo_score(tempo, NULL,
				sizeof(invalid) / sizeof(invalid[0])) ==
				BPMA_TEMPO_INVALID_ARGUMENT,
		"null scoring arguments were accepted");
	expect(!bpma_tempo_grid(NULL, NULL) &&
			bpma_tempo_periodicity(
				NULL, &first_lag, &score_count) == NULL &&
			bpma_tempo_candidates(NULL, &candidate_count) == NULL &&
			bpma_tempo_candidates(tempo, NULL) == NULL,
		"null accessors were accepted");
	bpma_tempo_destroy(tempo);
	bpma_tempo_destroy(NULL);
}

static int run_benchmark(void) {
	float *envelope =
		calloc(TEST_MAXIMUM_ENVELOPE_COUNT_48KHZ, sizeof(*envelope));
	struct bpma_tempo *tempo = create_tempo(UINT32_C(48000), 512,
		BPMA_TEMPO_DEFAULT_MINIMUM_BPM, BPMA_TEMPO_DEFAULT_MAXIMUM_BPM);
	if (envelope == NULL || tempo == NULL) {
		free(envelope);
		bpma_tempo_destroy(tempo);
		return 1;
	}
	for (size_t index = 0; index < TEST_MAXIMUM_ENVELOPE_COUNT_48KHZ;
		index += 47) {
		envelope[index] = 1.0F;
	}
	const enum bpma_tempo_status status = bpma_tempo_score(
		tempo, envelope, TEST_MAXIMUM_ENVELOPE_COUNT_48KHZ);
	free(envelope);
	bpma_tempo_destroy(tempo);
	return status == BPMA_TEMPO_OK ? 0 : 1;
}

int main(int argc, char **argv) {
	if (argc == 2 && strcmp(argv[1], "--benchmark") == 0) {
		return run_benchmark();
	}
	test_exact_rate_and_lag_bounds();
	test_bpm_lag_round_trips();
	test_periodic_envelopes_across_range();
	test_harmonics_and_overlap_normalization();
	test_silence_constant_and_edge_overlap();
	test_invalid_and_insufficient_data();

	return failures == 0 ? 0 : 1;
}
