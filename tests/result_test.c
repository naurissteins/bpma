#include "analysis/result.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("result_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static struct bpma_signal_quality strong_quality(void) {
	return (struct bpma_signal_quality){
		.analyzed_duration_seconds = 24.0,
		.activity_span_seconds = 23.0,
		.normalization_rms = 0.25,
		.active_onset_count = 48,
		.usable = true,
	};
}

static struct bpma_tempo_consensus_result strong_consensus(void) {
	return (struct bpma_tempo_consensus_result){
		.bpm = 120.0,
		.agreement = 1.0F,
		.peak_prominence = 0.90F,
		.candidate_separation = 0.35F,
		.harmonic_strength = 0.90F,
		.region_count = 4,
		.usable_region_count = 4,
		.contributing_region_count = 4,
		.agreeing_region_count = 4,
		.valid = true,
	};
}

static bool evaluate(const struct bpma_signal_quality *quality,
	const struct bpma_tempo_consensus_result *consensus,
	struct bpm_result *result) {
	return bpma_result_evaluate(quality, consensus, result) ==
	       BPMA_RESULT_OK;
}

static bool results_equal(
	const struct bpm_result *left, const struct bpm_result *right) {
	return left->valid == right->valid && left->bpm == right->bpm &&
	       left->confidence == right->confidence;
}

static void test_strong_result_and_confidence(void) {
	const struct bpma_signal_quality quality = strong_quality();
	const struct bpma_tempo_consensus_result consensus = strong_consensus();
	struct bpm_result first = {0};
	struct bpm_result second = {0};

	expect(evaluate(&quality, &consensus, &first) && first.valid &&
			first.bpm == 120.0 && isfinite(first.confidence) &&
			first.confidence >= 0.0F && first.confidence <= 1.0F,
		"strong evidence did not produce a bounded result");
	expect(evaluate(&quality, &consensus, &second) &&
			results_equal(&first, &second),
		"result evaluation was not deterministic");
}

static void test_signal_rejection_rules(void) {
	struct bpma_signal_quality quality = strong_quality();
	const struct bpma_tempo_consensus_result consensus = strong_consensus();
	struct bpm_result result = {0};

	quality.analyzed_duration_seconds = 7.99;
	quality.activity_span_seconds = 7.0;
	expect(evaluate(&quality, &consensus, &result) && !result.valid &&
			result.bpm == 0.0,
		"too-short evidence produced a BPM");
	quality = strong_quality();
	quality.active_onset_count = 3;
	expect(evaluate(&quality, &consensus, &result) && !result.valid,
		"too-few onsets produced a BPM");
	quality = strong_quality();
	quality.activity_span_seconds = 3.99;
	expect(evaluate(&quality, &consensus, &result) && !result.valid,
		"too-short activity span produced a BPM");
	quality = strong_quality();
	quality.usable = false;
	expect(evaluate(&quality, &consensus, &result) && !result.valid,
		"unusable signal evidence produced a BPM");
	quality = strong_quality();
	quality.normalization_rms = 0.5e-6;
	expect(evaluate(&quality, &consensus, &result) && !result.valid &&
			result.confidence == 0.0F,
		"sub-roundoff activity produced a confidence score");
}

static void test_rhythmic_rejection_rules(void) {
	const struct bpma_signal_quality quality = strong_quality();
	struct bpma_tempo_consensus_result consensus = strong_consensus();
	struct bpm_result strong = {0};
	struct bpm_result ambiguous = {0};
	struct bpm_result weak = {0};

	expect(evaluate(&quality, &consensus, &strong) && strong.valid,
		"strong comparison result failed");
	consensus.agreement = 0.50F;
	consensus.conflicting = true;
	expect(evaluate(&quality, &consensus, &ambiguous) && !ambiguous.valid &&
			strong.confidence > ambiguous.confidence,
		"regional conflict was not rejected with lower confidence");
	consensus = strong_consensus();
	consensus.peak_prominence = 0.05F;
	consensus.candidate_separation = 0.02F;
	consensus.harmonic_strength = 0.29F;
	expect(evaluate(&quality, &consensus, &weak) && !weak.valid &&
			weak.bpm == 0.0 && strong.confidence > weak.confidence,
		"weak periodic evidence produced a BPM");
}

static void test_short_global_fallback(void) {
	struct bpma_signal_quality quality = strong_quality();
	struct bpma_tempo_consensus_result consensus = strong_consensus();
	struct bpm_result result = {0};
	quality.analyzed_duration_seconds = 10.0;
	quality.activity_span_seconds = 9.0;
	quality.active_onset_count = 20;
	consensus.agreement = 0.0F;
	consensus.region_count = 0;
	consensus.usable_region_count = 0;
	consensus.contributing_region_count = 0;
	consensus.agreeing_region_count = 0;
	consensus.used_global_fallback = true;

	expect(evaluate(&quality, &consensus, &result) && result.valid &&
			result.bpm == 120.0 && result.confidence >= 0.0F &&
			result.confidence <= 1.0F,
		"strong short input did not use the global evidence fallback");
}

static void test_amplitude_independence(void) {
	struct bpma_signal_quality quiet = strong_quality();
	struct bpma_signal_quality loud = strong_quality();
	const struct bpma_tempo_consensus_result consensus = strong_consensus();
	struct bpm_result quiet_result = {0};
	struct bpm_result loud_result = {0};
	quiet.normalization_rms = 0.0001;
	loud.normalization_rms = 100.0;

	expect(evaluate(&quiet, &consensus, &quiet_result) &&
			evaluate(&loud, &consensus, &loud_result) &&
			results_equal(&quiet_result, &loud_result),
		"normalization scale changed the published result");
}

static void test_no_candidate_and_invalid_data(void) {
	struct bpma_signal_quality quality = strong_quality();
	struct bpma_tempo_consensus_result consensus = {0};
	struct bpm_result result = {
		.bpm = 128.0,
		.confidence = 1.0F,
		.valid = true,
	};

	expect(evaluate(&quality, &consensus, &result) && !result.valid &&
			result.bpm == 0.0 && result.confidence == 0.0F,
		"missing tempo evidence exposed a stale result");
	consensus.harmonic_strength = 0.5F;
	expect(bpma_result_evaluate(&quality, &consensus, &result) ==
			BPMA_RESULT_INVALID_DATA,
		"invalid consensus retained stale candidate evidence");
	consensus = strong_consensus();
	consensus.peak_prominence = NAN;
	expect(bpma_result_evaluate(&quality, &consensus, &result) ==
				BPMA_RESULT_INVALID_DATA &&
			!result.valid && result.bpm == 0.0,
		"non-finite evidence was accepted or clamped");
	consensus = strong_consensus();
	consensus.agreeing_region_count = 5;
	expect(bpma_result_evaluate(&quality, &consensus, &result) ==
			BPMA_RESULT_INVALID_DATA,
		"inconsistent region counts were accepted");
	consensus = strong_consensus();
	quality = strong_quality();
	quality.activity_span_seconds = 25.0;
	expect(bpma_result_evaluate(&quality, &consensus, &result) ==
			BPMA_RESULT_INVALID_DATA,
		"impossible signal duration evidence was accepted");
}

static void test_invalid_arguments(void) {
	const struct bpma_signal_quality quality = strong_quality();
	const struct bpma_tempo_consensus_result consensus = strong_consensus();
	struct bpm_result result = {0};

	expect(bpma_result_evaluate(NULL, &consensus, &result) ==
				BPMA_RESULT_INVALID_ARGUMENT &&
			bpma_result_evaluate(&quality, NULL, &result) ==
				BPMA_RESULT_INVALID_ARGUMENT &&
			bpma_result_evaluate(&quality, &consensus, NULL) ==
				BPMA_RESULT_INVALID_ARGUMENT,
		"null result-policy arguments were accepted");
}

int main(void) {
	test_strong_result_and_confidence();
	test_signal_rejection_rules();
	test_rhythmic_rejection_rules();
	test_short_global_fallback();
	test_amplitude_independence();
	test_no_candidate_and_invalid_data();
	test_invalid_arguments();
	return failures == 0 ? 0 : 1;
}
