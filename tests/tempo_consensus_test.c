#include "analysis/tempo_consensus.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
	TEST_ENVELOPE_RATE = 100,
	TEST_REGION_SIZE = 1200,
	TEST_LONG_COUNT = 4800,
};

static unsigned int failures;

struct click_pattern {
	size_t start;
	size_t end;
	size_t period;
	float strength;
};

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_consensus_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static struct bpma_tempo_consensus *create_consensus(void) {
	const struct bpma_tempo_config config = {
		.sample_rate = TEST_ENVELOPE_RATE,
		.hop_size = 1,
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
	};
	struct bpma_tempo_consensus *consensus = NULL;
	if (bpma_tempo_consensus_create(&config, &consensus) != BPMA_TEMPO_OK) {
		return NULL;
	}
	return consensus;
}

static void fill_clicks(float *envelope, struct click_pattern pattern) {
	for (size_t index = pattern.start; index < pattern.end;
		index += pattern.period) {
		envelope[index] = pattern.strength;
	}
}

static bool analyze(struct bpma_tempo_consensus *consensus,
	const float *envelope, size_t count,
	struct bpma_tempo_consensus_result *result) {
	return bpma_tempo_consensus_analyze(
		       consensus, envelope, count, result) == BPMA_TEMPO_OK;
}

static void test_short_global_fallback(void) {
	enum { SHORT_COUNT = 1000 };
	float envelope[SHORT_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .start = 0,
				      .end = SHORT_COUNT,
				      .period = 50,
				      .strength = 1.0F,
			      });
	struct bpma_tempo_consensus *consensus = create_consensus();
	struct bpma_tempo_consensus_result result = {0};

	expect(consensus != NULL &&
			analyze(consensus, envelope, SHORT_COUNT, &result),
		"short consensus analysis failed");
	expect(result.valid && result.used_global_fallback &&
			fabs(result.bpm - 120.0) < 0.5 &&
			result.region_count == 0 && result.agreement == 0.0F &&
			result.peak_prominence > 0.0F &&
			result.harmonic_strength > 0.0F,
		"short input did not use the documented global fallback");
	bpma_tempo_consensus_destroy(consensus);
}

static void test_region_boundaries(void) {
	float exact[TEST_REGION_SIZE] = {0};
	float trailing[2500] = {0};
	fill_clicks(exact, (struct click_pattern){
				   .start = 0,
				   .end = TEST_REGION_SIZE,
				   .period = 50,
				   .strength = 1.0F,
			   });
	fill_clicks(trailing, (struct click_pattern){
				      .start = 0,
				      .end = 2500,
				      .period = 50,
				      .strength = 1.0F,
			      });
	struct bpma_tempo_consensus *consensus = create_consensus();
	struct bpma_tempo_consensus_result result = {0};

	expect(consensus != NULL &&
			analyze(consensus, exact, TEST_REGION_SIZE, &result) &&
			result.valid && !result.used_global_fallback &&
			result.region_count == 1 &&
			result.usable_region_count == 1,
		"one exact region was not analyzed");
	expect(analyze(consensus, trailing, 2500, &result) && result.valid &&
			result.region_count == 4 &&
			result.contributing_region_count == 4 &&
			result.agreeing_region_count == 4,
		"anchored final region was discarded or duplicated");
	bpma_tempo_consensus_destroy(consensus);
}

static void test_silent_intro(void) {
	enum { ENVELOPE_COUNT = 3000 };
	float envelope[ENVELOPE_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .start = TEST_REGION_SIZE,
				      .end = ENVELOPE_COUNT,
				      .period = 50,
				      .strength = 1.0F,
			      });
	struct bpma_tempo_consensus *consensus = create_consensus();
	struct bpma_tempo_consensus_result result = {0};

	expect(consensus != NULL &&
			analyze(consensus, envelope, ENVELOPE_COUNT, &result),
		"silent-intro consensus analysis failed");
	expect(result.valid && fabs(result.bpm - 120.0) < 0.5 &&
			result.region_count == 4 &&
			result.usable_region_count == 3 &&
			result.agreeing_region_count == 3 &&
			!result.conflicting,
		"silent intro controlled or invalidated the consensus");
	bpma_tempo_consensus_destroy(consensus);
}

static void test_majority_with_short_outlier(void) {
	float envelope[TEST_LONG_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .start = 0,
				      .end = TEST_LONG_COUNT,
				      .period = 50,
				      .strength = 1.0F,
			      });
	memset(&envelope[1800], 0, 1200 * sizeof(*envelope));
	fill_clicks(envelope, (struct click_pattern){
				      .start = 1800,
				      .end = 3000,
				      .period = 40,
				      .strength = 1.0F,
			      });
	struct bpma_tempo_consensus *consensus = create_consensus();
	struct bpma_tempo_consensus_result result = {0};

	expect(consensus != NULL &&
			analyze(consensus, envelope, TEST_LONG_COUNT, &result),
		"outlier consensus analysis failed");
	expect(result.valid && fabs(result.bpm - 120.0) < 0.5 &&
			result.agreeing_region_count >
				result.contributing_region_count / 2 &&
			!result.conflicting,
		"short outlier displaced the consistent majority tempo");
	bpma_tempo_consensus_destroy(consensus);
}

static void test_conflicting_sections(void) {
	enum { ENVELOPE_COUNT = 3600 };
	float envelope[ENVELOPE_COUNT] = {0};
	fill_clicks(envelope, (struct click_pattern){
				      .start = 0,
				      .end = 1800,
				      .period = 50,
				      .strength = 1.0F,
			      });
	fill_clicks(envelope, (struct click_pattern){
				      .start = 1800,
				      .end = ENVELOPE_COUNT,
				      .period = 40,
				      .strength = 1.0F,
			      });
	struct bpma_tempo_consensus *consensus = create_consensus();
	struct bpma_tempo_consensus_result result = {0};

	expect(consensus != NULL &&
			analyze(consensus, envelope, ENVELOPE_COUNT, &result),
		"conflicting consensus analysis failed");
	expect(result.valid && result.conflicting && result.agreement < 0.60F &&
			result.agreeing_region_count <
				result.contributing_region_count,
		"conflicting sections produced false agreement");
	bpma_tempo_consensus_destroy(consensus);
}

static void test_amplitude_independent_consensus(void) {
	float quiet[TEST_REGION_SIZE] = {0};
	float loud[TEST_REGION_SIZE] = {0};
	fill_clicks(quiet, (struct click_pattern){
				   .start = 0,
				   .end = TEST_REGION_SIZE,
				   .period = 50,
				   .strength = 0.75F,
			   });
	fill_clicks(loud, (struct click_pattern){
				  .start = 0,
				  .end = TEST_REGION_SIZE,
				  .period = 50,
				  .strength = 8.0F,
			  });
	struct bpma_tempo_consensus *consensus = create_consensus();
	struct bpma_tempo_consensus_result quiet_result = {0};
	struct bpma_tempo_consensus_result loud_result = {0};

	expect(consensus != NULL &&
			analyze(consensus, quiet, TEST_REGION_SIZE,
				&quiet_result) &&
			analyze(consensus, loud, TEST_REGION_SIZE,
				&loud_result),
		"amplitude consensus analysis failed");
	expect(quiet_result.valid && loud_result.valid &&
			quiet_result.bpm == loud_result.bpm &&
			quiet_result.agreement == loud_result.agreement &&
			quiet_result.peak_prominence ==
				loud_result.peak_prominence &&
			quiet_result.candidate_separation ==
				loud_result.candidate_separation &&
			quiet_result.harmonic_strength ==
				loud_result.harmonic_strength,
		"raw amplitude changed regional consensus weight");
	bpma_tempo_consensus_destroy(consensus);
}

static void test_invalid_arguments(void) {
	const struct bpma_tempo_config invalid_config = {0};
	float envelope[102] = {0};
	struct bpma_tempo_consensus *consensus = NULL;
	struct bpma_tempo_consensus_result result = {
		.bpm = 120.0,
		.valid = true,
	};

	expect(bpma_tempo_consensus_create(NULL, &consensus) ==
				BPMA_TEMPO_INVALID_ARGUMENT &&
			bpma_tempo_consensus_create(
				&invalid_config, &consensus) ==
				BPMA_TEMPO_UNSUPPORTED_CONFIGURATION &&
			bpma_tempo_consensus_create(&invalid_config, NULL) ==
				BPMA_TEMPO_INVALID_ARGUMENT,
		"invalid consensus creation was accepted");
	expect(bpma_tempo_consensus_analyze(NULL, envelope, 102, &result) ==
			BPMA_TEMPO_INVALID_ARGUMENT,
		"null consensus analysis was accepted");
	consensus = create_consensus();
	expect(consensus != NULL &&
			bpma_tempo_consensus_analyze(consensus, NULL, 102,
				&result) == BPMA_TEMPO_INVALID_ARGUMENT &&
			bpma_tempo_consensus_analyze(consensus, envelope, 102,
				NULL) == BPMA_TEMPO_INVALID_ARGUMENT,
		"null consensus data or result was accepted");
	envelope[0] = NAN;
	expect(bpma_tempo_consensus_analyze(consensus, envelope, 102,
		       &result) == BPMA_TEMPO_INVALID_DATA &&
			!result.valid && result.bpm == 0.0,
		"invalid envelope exposed a stale consensus result");
	bpma_tempo_consensus_destroy(consensus);
	bpma_tempo_consensus_destroy(NULL);
}

int main(void) {
	test_short_global_fallback();
	test_region_boundaries();
	test_silent_intro();
	test_majority_with_short_outlier();
	test_conflicting_sections();
	test_amplitude_independent_consensus();
	test_invalid_arguments();
	return failures == 0 ? 0 : 1;
}
