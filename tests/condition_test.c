#include "analysis/condition.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
	TEST_ENVELOPE_RATE = 100,
	TEST_LONG_COUNT = 1000,
};

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("condition_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool near(double actual, double expected, double tolerance) {
	return fabs(actual - expected) <= tolerance;
}

static struct bpma_condition_config test_config(void) {
	return (struct bpma_condition_config){
		.sample_rate = TEST_ENVELOPE_RATE,
		.hop_size = 1,
	};
}

static void test_silence_and_steady_floor(void) {
	const struct bpma_condition_config config = test_config();
	float silence[TEST_LONG_COUNT] = {0};
	float floor[TEST_LONG_COUNT] = {0};
	float conditioned[TEST_LONG_COUNT] = {0};
	struct bpma_signal_quality quality = {0};

	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		floor[index] = 0.02F;
	}
	expect(bpma_condition_envelope(&config, silence, TEST_LONG_COUNT,
		       conditioned, &quality) == BPMA_CONDITION_OK,
		"silence conditioning failed");
	expect(quality.normalization_rms == 0.0 &&
			quality.active_onset_count == 0 && !quality.usable,
		"silence was marked usable");
	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		expect(isfinite(conditioned[index]) &&
				conditioned[index] == 0.0F,
			"silence produced a nonzero conditioned value");
	}

	expect(bpma_condition_envelope(&config, floor, TEST_LONG_COUNT,
		       conditioned, &quality) == BPMA_CONDITION_OK,
		"steady-floor conditioning failed");
	expect(quality.normalization_rms == 0.0 &&
			quality.active_onset_count == 0 && !quality.usable,
		"steady floor produced onset activity");
}

struct click_levels {
	float floor;
	float height;
};

static void fill_click_envelope(
	float *values, const struct click_levels *levels) {
	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		values[index] = levels->floor;
	}
	for (size_t index = 100; index < TEST_LONG_COUNT; index += 100) {
		values[index] += levels->height;
	}
}

static void test_amplitude_invariance(void) {
	const struct bpma_condition_config config = test_config();
	float quiet[TEST_LONG_COUNT] = {0};
	float loud[TEST_LONG_COUNT] = {0};
	float quiet_conditioned[TEST_LONG_COUNT] = {0};
	float loud_conditioned[TEST_LONG_COUNT] = {0};
	struct bpma_signal_quality quiet_quality = {0};
	struct bpma_signal_quality loud_quality = {0};
	const struct click_levels quiet_levels = {
		.floor = 0.01F,
		.height = 0.1F,
	};
	const struct click_levels loud_levels = {
		.floor = 0.04F,
		.height = 0.4F,
	};
	fill_click_envelope(quiet, &quiet_levels);
	fill_click_envelope(loud, &loud_levels);

	expect(bpma_condition_envelope(&config, quiet, TEST_LONG_COUNT,
		       quiet_conditioned, &quiet_quality) == BPMA_CONDITION_OK,
		"quiet click conditioning failed");
	expect(bpma_condition_envelope(&config, loud, TEST_LONG_COUNT,
		       loud_conditioned, &loud_quality) == BPMA_CONDITION_OK,
		"loud click conditioning failed");
	expect(quiet_quality.usable && loud_quality.usable &&
			quiet_quality.active_onset_count == 9 &&
			loud_quality.active_onset_count == 9,
		"equivalent click trains changed qualification");
	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		expect(near(quiet_conditioned[index], loud_conditioned[index],
			       1.0e-5),
			"amplitude scaling changed the conditioned shape");
	}
}

static void test_ramp_with_transients(void) {
	const struct bpma_condition_config config = test_config();
	const size_t clicks[] = {200, 400, 600, 800};
	float raw[TEST_LONG_COUNT] = {0};
	float conditioned[TEST_LONG_COUNT] = {0};
	struct bpma_signal_quality quality = {0};

	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		raw[index] = 0.01F + (float)index * 0.00001F;
	}
	for (size_t index = 0; index < 4; ++index) {
		raw[clicks[index]] += 0.5F;
	}
	expect(bpma_condition_envelope(&config, raw, TEST_LONG_COUNT,
		       conditioned, &quality) == BPMA_CONDITION_OK,
		"ramp conditioning failed");
	expect(quality.usable && quality.active_onset_count == 4,
		"ramp transients were not qualified");
	for (size_t index = 0; index < 4; ++index) {
		expect(conditioned[clicks[index]] > 10.0F,
			"gradual gain change dominated a transient");
	}
	expect(conditioned[500] < 0.01F,
		"interior ramp remained in the conditioned envelope");
}

static void test_steady_noise(void) {
	const struct bpma_condition_config config = test_config();
	float raw[TEST_LONG_COUNT] = {0};
	float conditioned[TEST_LONG_COUNT] = {0};
	struct bpma_signal_quality quality = {0};
	uint32_t state = UINT32_C(0x12345678);

	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		state = state * UINT32_C(1664525) + UINT32_C(1013904223);
		raw[index] = 0.02F + (float)(state >> 24) / 255.0F * 0.002F;
	}
	expect(bpma_condition_envelope(&config, raw, TEST_LONG_COUNT,
		       conditioned, &quality) == BPMA_CONDITION_OK,
		"steady-noise conditioning failed");
	expect(isfinite(quality.normalization_rms) &&
			quality.normalization_rms > 0.0 &&
			quality.analyzed_duration_seconds == 10.0,
		"steady-noise statistics were invalid");

	double mean_square = 0.0;
	for (size_t index = 0; index < TEST_LONG_COUNT; ++index) {
		expect(isfinite(conditioned[index]) &&
				conditioned[index] >= 0.0F,
			"steady noise produced invalid conditioned data");
		mean_square += (double)conditioned[index] * conditioned[index];
	}
	expect(near(mean_square / (double)TEST_LONG_COUNT, 1.0, 1.0e-5),
		"steady-noise envelope was not RMS-normalized");
}

static void test_short_and_sparse_input(void) {
	const struct bpma_condition_config config = test_config();
	float raw[TEST_LONG_COUNT] = {0};
	float conditioned[TEST_LONG_COUNT] = {0};
	struct bpma_signal_quality quality = {0};

	raw[100] = 1.0F;
	raw[400] = 1.0F;
	raw[700] = 1.0F;
	expect(bpma_condition_envelope(&config, raw, TEST_LONG_COUNT,
		       conditioned, &quality) == BPMA_CONDITION_OK,
		"sparse conditioning failed");
	expect(!quality.usable && quality.active_onset_count == 3,
		"sparse input was marked usable");

	raw[200] = 1.0F;
	raw[300] = 1.0F;
	expect(bpma_condition_envelope(&config, raw, 500, conditioned,
		       &quality) == BPMA_CONDITION_OK,
		"short conditioning failed");
	expect(!quality.usable && quality.analyzed_duration_seconds == 5.0,
		"short input was marked usable");
}

static void test_centered_window_edges(void) {
	const struct bpma_condition_config config = {
		.sample_rate = 2,
		.hop_size = 1,
	};
	const float raw[] = {0.0F, 3.0F, 0.0F};
	float conditioned[3] = {0};
	struct bpma_signal_quality quality = {0};

	expect(bpma_condition_envelope(&config, raw, 3, conditioned,
		       &quality) == BPMA_CONDITION_OK,
		"edge-window conditioning failed");
	expect(conditioned[0] == 0.0F &&
			near(conditioned[1], sqrt(3.0), 1.0e-6) &&
			conditioned[2] == 0.0F,
		"centered local mean used incorrect edge bounds");
	expect(near(quality.normalization_rms, sqrt(4.0 / 3.0), 1.0e-6),
		"RMS normalization scale was incorrect");
}

static void test_invalid_arguments(void) {
	const struct bpma_condition_config config = test_config();
	const struct bpma_condition_config zero_rate = {0};
	const struct bpma_condition_config long_hop = {
		.sample_rate = 100,
		.hop_size = 101,
	};
	const float nan_raw[] = {NAN};
	const float negative_raw[] = {-1.0F};
	float conditioned[] = {7.0F};
	struct bpma_signal_quality quality = {0};

	expect(bpma_condition_envelope(NULL, NULL, 0, NULL, &quality) ==
			BPMA_CONDITION_INVALID_ARGUMENT,
		"null configuration was accepted");
	expect(bpma_condition_envelope(&zero_rate, NULL, 0, NULL, &quality) ==
			BPMA_CONDITION_UNSUPPORTED_CONFIGURATION,
		"zero sample rate was accepted");
	expect(bpma_condition_envelope(&long_hop, NULL, 0, NULL, &quality) ==
			BPMA_CONDITION_UNSUPPORTED_CONFIGURATION,
		"hop longer than one second was accepted");
	expect(bpma_condition_envelope(&config, NULL, 1, conditioned,
		       &quality) == BPMA_CONDITION_INVALID_ARGUMENT,
		"null raw envelope was accepted");
	expect(bpma_condition_envelope(&config, conditioned, 1, conditioned,
		       &quality) == BPMA_CONDITION_INVALID_ARGUMENT,
		"overlapping envelope storage was accepted");
	expect(bpma_condition_envelope(&config, nan_raw, 1, conditioned,
		       &quality) == BPMA_CONDITION_NONFINITE_DATA &&
			conditioned[0] == 7.0F,
		"non-finite raw data changed the output");
	expect(bpma_condition_envelope(&config, negative_raw, 1, conditioned,
		       &quality) == BPMA_CONDITION_NONFINITE_DATA &&
			conditioned[0] == 7.0F,
		"negative raw data changed the output");
	expect(bpma_condition_envelope(&config, NULL, 0, NULL, &quality) ==
				BPMA_CONDITION_OK &&
			!quality.usable,
		"empty envelope was not handled as unusable");
}

int main(void) {
	test_silence_and_steady_floor();
	test_amplitude_invariance();
	test_ramp_with_transients();
	test_steady_noise();
	test_short_and_sparse_input();
	test_centered_window_edges();
	test_invalid_arguments();

	return failures == 0 ? 0 : 1;
}
