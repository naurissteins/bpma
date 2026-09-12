#include "analysis/onset.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("onset_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool near(float actual, float expected, float tolerance) {
	return fabsf(actual - expected) <= tolerance;
}

static void test_rectified_flux(void) {
	const struct bpma_onset_config config = {
		.magnitude_count = 4,
		.maximum_envelope_count = 4,
	};
	const float first[] = {1.0F, 2.0F, 3.0F, 4.0F};
	const float second[] = {2.0F, 1.0F, 5.0F, 4.0F};
	const float falling[] = {1.0F, 1.0F, 4.0F, 3.0F};
	struct bpma_onset *onset = NULL;
	float flux = -1.0F;

	expect(bpma_onset_create(&config, &onset) == BPMA_ONSET_OK,
		"valid configuration was rejected");
	if (onset == NULL) {
		return;
	}
	expect(bpma_onset_reserve(onset, 3) == BPMA_ONSET_OK,
		"envelope reservation failed");
	expect(bpma_onset_process(onset, first, 4, &flux) == BPMA_ONSET_OK &&
			flux == 0.0F,
		"first spectrum manufactured an onset");
	expect(bpma_onset_process(onset, second, 4, &flux) == BPMA_ONSET_OK &&
			near(flux, 0.75F, 1.0e-7F),
		"positive spectral differences were not averaged");
	expect(bpma_onset_process(onset, falling, 4, &flux) == BPMA_ONSET_OK &&
			flux == 0.0F,
		"falling spectral energy contributed to flux");

	size_t envelope_count = 0;
	const float *envelope = bpma_onset_envelope(onset, &envelope_count);
	expect(envelope_count == 3 && envelope != NULL,
		"envelope count did not match processed spectra");
	if (envelope != NULL && envelope_count == 3) {
		expect(envelope[0] == 0.0F &&
				near(envelope[1], 0.75F, 1.0e-7F) &&
				envelope[2] == 0.0F,
			"stored envelope values did not match returned flux");
	}
	bpma_onset_destroy(onset);
}

static void test_invalid_data_is_transactional(void) {
	const struct bpma_onset_config config = {
		.magnitude_count = 2,
		.maximum_envelope_count = 3,
	};
	const float valid[] = {0.25F, 0.5F};
	const float nonfinite[] = {NAN, 1.0F};
	const float negative[] = {-0.25F, 1.0F};
	struct bpma_onset *onset = NULL;
	float flux = 0.0F;

	expect(bpma_onset_create(&config, &onset) == BPMA_ONSET_OK,
		"transactional test creation failed");
	if (onset == NULL) {
		return;
	}
	expect(bpma_onset_reserve(onset, 3) == BPMA_ONSET_OK,
		"transactional test reservation failed");
	expect(bpma_onset_process(onset, valid, 2, &flux) == BPMA_ONSET_OK,
		"valid initial spectrum was rejected");
	expect(bpma_onset_process(onset, nonfinite, 2, &flux) ==
			BPMA_ONSET_NONFINITE_DATA,
		"non-finite magnitude was accepted");
	expect(bpma_onset_process(onset, negative, 2, &flux) ==
			BPMA_ONSET_NONFINITE_DATA,
		"negative magnitude was accepted");

	size_t envelope_count = 0;
	const float *envelope = bpma_onset_envelope(onset, &envelope_count);
	expect(envelope_count == 1 && envelope != NULL && envelope[0] == 0.0F,
		"rejected input changed onset state");
	bpma_onset_destroy(onset);
}

static void test_checked_envelope_bound(void) {
	const struct bpma_onset_config config = {
		.magnitude_count = 1,
		.maximum_envelope_count = 2,
	};
	const float magnitude[] = {1.0F};
	struct bpma_onset *onset = NULL;
	float flux = 0.0F;

	expect(bpma_onset_create(&config, &onset) == BPMA_ONSET_OK,
		"bounded onset creation failed");
	if (onset == NULL) {
		return;
	}
	expect(bpma_onset_maximum_envelope_count(onset) == 2,
		"configured envelope bound changed");
	expect(bpma_onset_reserve(onset, 3) == BPMA_ONSET_ENVELOPE_LIMIT,
		"reservation exceeded the envelope bound");
	expect(bpma_onset_process(onset, magnitude, 1, &flux) ==
			BPMA_ONSET_CAPACITY_NOT_RESERVED,
		"processing allocated envelope storage implicitly");
	expect(bpma_onset_reserve(onset, 2) == BPMA_ONSET_OK,
		"bounded reservation failed");
	expect(bpma_onset_process(onset, magnitude, 1, &flux) ==
				BPMA_ONSET_OK &&
			bpma_onset_process(onset, magnitude, 1, &flux) ==
				BPMA_ONSET_OK,
		"reserved envelope values were not accepted");
	expect(bpma_onset_reserve(onset, 1) == BPMA_ONSET_ENVELOPE_LIMIT,
		"full envelope accepted another value");
	bpma_onset_destroy(onset);
}

static float linear_positive_difference(float previous, float current) {
	return current > previous ? current - previous : 0.0F;
}

static float log_positive_difference(float previous, float current) {
	const float difference = log1pf(current) - log1pf(previous);
	return difference > 0.0F ? difference : 0.0F;
}

static void test_linear_and_log_comparison(void) {
	const float levels[] = {0.0F, 0.25F, 0.25F, 1.0F};
	float linear[4] = {0};
	float compressed[4] = {0};

	for (size_t index = 1; index < 4; ++index) {
		linear[index] = linear_positive_difference(
			levels[index - 1], levels[index]);
		compressed[index] = log_positive_difference(
			levels[index - 1], levels[index]);
	}

	expect(linear[1] > 0.0F && linear[3] > 0.0F && compressed[1] > 0.0F &&
			compressed[3] > 0.0F,
		"compression changed synthetic onset timing");
	expect(linear[2] == 0.0F && compressed[2] == 0.0F,
		"steady level produced candidate flux");
	expect(compressed[3] / compressed[1] < linear[3] / linear[1],
		"log compression did not reduce level contrast");
}

static void test_arguments(void) {
	const struct bpma_onset_config zero_magnitudes = {
		.magnitude_count = 0,
		.maximum_envelope_count = 1,
	};
	const struct bpma_onset_config zero_envelope = {
		.magnitude_count = 1,
		.maximum_envelope_count = 0,
	};
	struct bpma_onset *onset = NULL;
	size_t count = 9;

	expect(bpma_onset_create(NULL, &onset) == BPMA_ONSET_INVALID_ARGUMENT,
		"null configuration was accepted");
	expect(bpma_onset_create(&zero_magnitudes, &onset) ==
			BPMA_ONSET_UNSUPPORTED_CONFIGURATION,
		"zero magnitude count was accepted");
	expect(bpma_onset_create(&zero_envelope, &onset) ==
			BPMA_ONSET_UNSUPPORTED_CONFIGURATION,
		"zero envelope bound was accepted");
	expect(bpma_onset_create(&zero_envelope, NULL) ==
			BPMA_ONSET_INVALID_ARGUMENT,
		"null onset output was accepted");
	expect(bpma_onset_reserve(NULL, 1) == BPMA_ONSET_INVALID_ARGUMENT,
		"null onset reservation was accepted");
	expect(bpma_onset_envelope(NULL, &count) == NULL && count == 0,
		"null onset exposed envelope storage");
	expect(bpma_onset_envelope(NULL, NULL) == NULL,
		"null envelope count was accepted");
	bpma_onset_destroy(NULL);
}

int main(void) {
	test_rectified_flux();
	test_invalid_data_is_transactional();
	test_checked_envelope_bound();
	test_linear_and_log_comparison();
	test_arguments();

	return failures == 0 ? 0 : 1;
}
