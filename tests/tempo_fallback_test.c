#include "analysis/tempo_fallback.h"

#include <stdbool.h>
#include <stdio.h>

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("tempo_fallback_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static struct bpma_tempo_consensus_result consensus(double bpm) {
	return (struct bpma_tempo_consensus_result){
		.bpm = bpm,
		.valid = true,
	};
}

static void test_same_time_corroboration(void) {
	struct bpm_result result = {.bpm = 121.0, .valid = true};
	struct bpma_tempo_consensus_result fourier = consensus(121.0);
	const struct bpma_tempo_consensus_result reference = consensus(120.0);

	expect(bpma_tempo_fallback_corroborate(
		       &result, &fourier, &reference, &reference, 0) &&
			result.bpm == 120.0 && fourier.bpm == 120.0,
		"same-time evidence did not retain the autocorrelation tactus");
}

static void test_octave_corroboration(void) {
	struct bpm_result result = {.bpm = 140.0, .valid = true};
	struct bpma_tempo_consensus_result fourier = consensus(140.0);
	const struct bpma_tempo_consensus_result unrelated = consensus(93.0);
	const struct bpma_tempo_consensus_result half_time = consensus(70.0);

	expect(bpma_tempo_fallback_corroborate(
		       &result, &fourier, &unrelated, &half_time, 0) &&
			result.bpm == 70.0 && fourier.bpm == 70.0,
		"octave evidence did not retain the related autocorrelation "
		"tactus");
}

static void test_unrelated_and_invalid_rejection(void) {
	struct bpm_result result = {.bpm = 120.0, .valid = true};
	struct bpma_tempo_consensus_result fourier = consensus(120.0);
	const struct bpma_tempo_consensus_result unrelated = consensus(91.0);
	const struct bpma_tempo_consensus_result invalid = {0};

	expect(!bpma_tempo_fallback_corroborate(
		       &result, &fourier, &unrelated, &invalid, 0),
		"unrelated evidence was accepted");
	expect(!bpma_tempo_fallback_corroborate(
		       NULL, &fourier, &unrelated, &invalid, 0) &&
			!bpma_tempo_fallback_corroborate(
				&result, NULL, &unrelated, &invalid, 0),
		"null corroboration arguments were accepted");
	result.valid = false;
	expect(!bpma_tempo_fallback_corroborate(
		       &result, &fourier, &fourier, &fourier, 0),
		"invalid Fourier result was accepted");
}

static void test_high_tempo_rejection(void) {
	struct bpm_result result = {.bpm = 190.0, .valid = true};
	struct bpma_tempo_consensus_result fourier = consensus(190.0);
	const struct bpma_tempo_consensus_result high = consensus(190.0);

	expect(!bpma_tempo_fallback_corroborate(
		       &result, &fourier, &high, &high, 0),
		"corroborated tempo above the fallback ceiling was accepted");
}

static void test_reference_region_floor(void) {
	struct bpm_result result = {.bpm = 120.0, .valid = true};
	struct bpma_tempo_consensus_result corroborator = consensus(120.0);
	struct bpma_tempo_consensus_result reference = consensus(120.0);
	reference.agreeing_region_count = 1;

	expect(!bpma_tempo_fallback_corroborate(
		       &result, &corroborator, &reference, &reference, 2),
		"one-region reference passed a two-region floor");
	reference.agreeing_region_count = 2;
	expect(bpma_tempo_fallback_corroborate(
		       &result, &corroborator, &reference, &reference, 2),
		"two-region reference did not meet its region floor");
}

int main(void) {
	test_same_time_corroboration();
	test_octave_corroboration();
	test_unrelated_and_invalid_rejection();
	test_high_tempo_rejection();
	test_reference_region_floor();
	return failures == 0 ? 0 : 1;
}
