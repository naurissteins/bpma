#include "analysis/fft.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum {
	TEST_MAX_INPUT_SIZE = BPMA_FFT_MAX_INPUT_SIZE,
	TEST_MAX_BIN_COUNT = BPMA_FFT_MAX_INPUT_SIZE / 2 + 1,
	TEST_SINE_SIZE = 2048,
	TEST_SINE_BIN = 37,
};

static const float TEST_PI = 3.14159265358979323846F;
static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("fft_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool close_to(float actual, float expected, float tolerance) {
	return isfinite(actual) && fabsf(actual - expected) <= tolerance;
}

static bool all_bins_match(const struct bpma_fft_bin *bins, size_t bin_count,
	struct bpma_fft_bin expected, float tolerance) {
	for (size_t index = 0; index < bin_count; ++index) {
		if (!close_to(bins[index].real, expected.real, tolerance) ||
			!close_to(bins[index].imaginary, expected.imaginary,
				tolerance)) {
			return false;
		}
	}
	return true;
}

static void test_impulse_and_dc(void) {
	static const size_t sizes[] = {256, 512, 1024, 2048, 4096, 8192};
	float input[TEST_MAX_INPUT_SIZE] = {0};
	struct bpma_fft_bin output[TEST_MAX_BIN_COUNT] = {0};

	for (size_t case_index = 0;
		case_index < sizeof(sizes) / sizeof(sizes[0]); ++case_index) {
		const size_t input_size = sizes[case_index];
		const size_t bin_count = input_size / 2 + 1;
		struct bpma_fft *fft = NULL;
		expect(bpma_fft_create(input_size, &fft) == BPMA_FFT_OK,
			"supported FFT size was rejected");
		if (fft == NULL) {
			continue;
		}

		expect(bpma_fft_input_size(fft) == input_size,
			"stored input size did not match");
		expect(bpma_fft_bin_count(fft) == bin_count,
			"output bin count did not match");

		for (size_t index = 0; index < input_size; ++index) {
			input[index] = 0.0F;
		}
		input[0] = 1.0F;
		expect(bpma_fft_forward(fft, input, input_size, output,
			       bin_count) == BPMA_FFT_OK,
			"impulse transform failed");
		expect(all_bins_match(output, bin_count,
			       (struct bpma_fft_bin){.real = 1.0F}, 0.0001F),
			"impulse scaling did not match");

		for (size_t index = 0; index < input_size; ++index) {
			input[index] = 1.0F;
		}
		expect(bpma_fft_forward(fft, input, input_size, output,
			       bin_count) == BPMA_FFT_OK,
			"DC transform failed");
		expect(close_to(output[0].real, (float)input_size, 0.001F) &&
				close_to(output[0].imaginary, 0.0F, 0.001F),
			"DC bin scaling did not match");
		expect(all_bins_match(&output[1], bin_count - 1,
			       (struct bpma_fft_bin){0}, 0.001F),
			"constant input leaked outside DC");

		bpma_fft_destroy(fft);
	}
}

static void test_known_bin_sine(void) {
	float input[TEST_SINE_SIZE] = {0};
	struct bpma_fft_bin output[TEST_SINE_SIZE / 2 + 1] = {0};
	struct bpma_fft *fft = NULL;
	expect(bpma_fft_create(TEST_SINE_SIZE, &fft) == BPMA_FFT_OK,
		"sine FFT creation failed");
	if (fft == NULL) {
		return;
	}

	for (size_t index = 0; index < TEST_SINE_SIZE; ++index) {
		input[index] = sinf(2.0F * TEST_PI * (float)TEST_SINE_BIN *
				    (float)index / (float)TEST_SINE_SIZE);
	}

	expect(bpma_fft_forward(fft, input, TEST_SINE_SIZE, output,
		       TEST_SINE_SIZE / 2 + 1) == BPMA_FFT_OK,
		"sine transform failed");

	size_t peak_bin = 0;
	float peak_power = -1.0F;
	for (size_t index = 0; index < TEST_SINE_SIZE / 2 + 1; ++index) {
		const float power =
			output[index].real * output[index].real +
			output[index].imaginary * output[index].imaginary;
		if (power > peak_power) {
			peak_power = power;
			peak_bin = index;
		}
	}

	expect(peak_bin == TEST_SINE_BIN,
		"known-frequency sine peaked in the wrong bin");
	expect(close_to(output[TEST_SINE_BIN].real, 0.0F, 0.1F),
		"sine-bin real component did not match");
	expect(close_to(output[TEST_SINE_BIN].imaginary,
		       -(float)TEST_SINE_SIZE / 2.0F, 0.1F),
		"sine-bin imaginary scaling did not match");

	bpma_fft_destroy(fft);
}

static void test_bounds_and_invalid_data(void) {
	float input[BPMA_FFT_MIN_INPUT_SIZE] = {0};
	struct bpma_fft_bin output[BPMA_FFT_MIN_INPUT_SIZE / 2 + 1] = {0};
	struct bpma_fft *fft = NULL;

	expect(bpma_fft_create(0, &fft) == BPMA_FFT_UNSUPPORTED_SIZE,
		"zero FFT size was accepted");
	expect(bpma_fft_create(BPMA_FFT_MIN_INPUT_SIZE - 1, &fft) ==
			BPMA_FFT_UNSUPPORTED_SIZE,
		"small FFT size was accepted");
	expect(bpma_fft_create(BPMA_FFT_MIN_INPUT_SIZE + 1, &fft) ==
			BPMA_FFT_UNSUPPORTED_SIZE,
		"non-power-of-two FFT size was accepted");
	expect(bpma_fft_create(BPMA_FFT_MAX_INPUT_SIZE + 1, &fft) ==
			BPMA_FFT_UNSUPPORTED_SIZE,
		"large FFT size was accepted");
	expect(bpma_fft_create(BPMA_FFT_MIN_INPUT_SIZE, NULL) ==
			BPMA_FFT_INVALID_ARGUMENT,
		"null FFT output was accepted");

	expect(bpma_fft_create(BPMA_FFT_MIN_INPUT_SIZE, &fft) == BPMA_FFT_OK,
		"bounds FFT creation failed");
	if (fft == NULL) {
		return;
	}

	const size_t bin_count = bpma_fft_bin_count(fft);
	expect(bpma_fft_forward(NULL, input, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count) == BPMA_FFT_INVALID_ARGUMENT,
		"null FFT was accepted");
	expect(bpma_fft_forward(fft, NULL, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count) == BPMA_FFT_INVALID_ARGUMENT,
		"null input was accepted");
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE, NULL,
		       bin_count) == BPMA_FFT_INVALID_ARGUMENT,
		"null output was accepted");
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE - 1, output,
		       bin_count) == BPMA_FFT_INVALID_ARGUMENT,
		"short input count was accepted");
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE + 1, output,
		       bin_count) == BPMA_FFT_INVALID_ARGUMENT,
		"long input count was accepted");
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count - 1) == BPMA_FFT_INVALID_ARGUMENT,
		"short output count was accepted");
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count + 1) == BPMA_FFT_INVALID_ARGUMENT,
		"long output count was accepted");

	input[0] = NAN;
	output[0].real = 123.0F;
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count) == BPMA_FFT_NONFINITE_DATA,
		"NaN input was accepted");
	expect(output[0].real == 123.0F, "NaN input changed caller output");
	input[0] = INFINITY;
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count) == BPMA_FFT_NONFINITE_DATA,
		"infinite input was accepted");
	expect(output[0].real == 123.0F,
		"infinite input changed caller output");

	for (size_t index = 0; index < BPMA_FFT_MIN_INPUT_SIZE; ++index) {
		input[index] = FLT_MAX;
	}
	expect(bpma_fft_forward(fft, input, BPMA_FFT_MIN_INPUT_SIZE, output,
		       bin_count) == BPMA_FFT_NONFINITE_DATA,
		"non-finite FFT output was accepted");
	expect(output[0].real == 123.0F,
		"non-finite FFT output changed caller output");

	expect(bpma_fft_input_size(NULL) == 0,
		"null FFT reported an input size");
	expect(bpma_fft_bin_count(NULL) == 0, "null FFT reported a bin count");
	bpma_fft_destroy(fft);
	bpma_fft_destroy(NULL);
}

int main(void) {
	test_impulse_and_dc();
	test_known_bin_sine();
	test_bounds_and_invalid_data();

	return failures == 0 ? 0 : 1;
}
