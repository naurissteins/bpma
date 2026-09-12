#include "analysis/spectrum.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
	TEST_SAMPLE_RATE = 48000,
	TEST_FRAME_SIZE = 256,
};

static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("spectrum_window_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool close_to(double actual, double expected, double tolerance) {
	return isfinite(actual) && fabs(actual - expected) <= tolerance;
}

static enum bpma_spectrum_status create_spectrum(
	struct bpma_spectrum_config config,
	struct bpma_spectrum **out_spectrum) {
	return bpma_spectrum_create(&config, out_spectrum);
}

static void test_hann_coefficients(void) {
	static const struct {
		size_t index;
		double coefficient;
	} references[] = {
		{0, 0.0},
		{1, 0.000151774011064},
		{2, 0.000607003902855},
		{127, 0.999962055057},
		{128, 0.999962055057},
		{255, 0.0},
	};
	struct bpma_spectrum *spectrum = NULL;
	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = TEST_SAMPLE_RATE,
			       .frame_size = TEST_FRAME_SIZE,
		       },
		       &spectrum) == BPMA_SPECTRUM_OK,
		"Hann spectrum creation failed");
	if (spectrum == NULL) {
		return;
	}

	for (size_t index = 0;
		index < sizeof(references) / sizeof(references[0]); ++index) {
		expect(close_to(bpma_spectrum_hann_coefficient(
					spectrum, references[index].index),
			       references[index].coefficient, 0.0000001),
			"Hann reference coefficient did not match");
	}
	for (size_t index = 0; index < TEST_FRAME_SIZE; ++index) {
		expect(bpma_spectrum_hann_coefficient(spectrum, index) ==
				bpma_spectrum_hann_coefficient(
					spectrum, TEST_FRAME_SIZE - 1 - index),
			"Hann coefficients were not symmetric");
	}

	bpma_spectrum_destroy(spectrum);
}

static void test_frequency_range(void) {
	static const struct {
		uint32_t sample_rate;
		size_t frame_size;
		size_t last_bin;
	} cases[] = {
		{UINT32_C(8000), 256, 128},
		{UINT32_C(44100), 2048, 743},
		{UINT32_C(48000), 2048, 682},
		{UINT32_C(96000), 4096, 682},
		{UINT32_C(192000), 8192, 682},
	};

	for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]);
		++index) {
		struct bpma_spectrum *spectrum = NULL;
		expect(create_spectrum(
			       (struct bpma_spectrum_config){
				       .sample_rate = cases[index].sample_rate,
				       .frame_size = cases[index].frame_size,
			       },
			       &spectrum) == BPMA_SPECTRUM_OK,
			"frequency-range spectrum creation failed");
		if (spectrum == NULL) {
			continue;
		}

		const size_t first_bin = bpma_spectrum_first_bin(spectrum);
		const size_t magnitude_count =
			bpma_spectrum_magnitude_count(spectrum);
		expect(first_bin == 1, "DC bin was not excluded");
		expect(first_bin + magnitude_count - 1 == cases[index].last_bin,
			"upper frequency bin did not match");
		expect(bpma_spectrum_bin_frequency_hz(spectrum, 0) >=
				(double)BPMA_SPECTRUM_MIN_FREQUENCY_HZ,
			"first frequency was below the supported range");
		expect(bpma_spectrum_bin_frequency_hz(
			       spectrum, magnitude_count - 1) <=
				(double)BPMA_SPECTRUM_MAX_FREQUENCY_HZ,
			"last frequency exceeded the supported range");

		bpma_spectrum_destroy(spectrum);
	}
}

static void test_arguments_and_nonfinite_input(void) {
	float samples[TEST_FRAME_SIZE] = {0};
	const float *magnitudes = NULL;
	size_t magnitude_count = 0;
	struct bpma_spectrum *spectrum = NULL;

	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = 0,
			       .frame_size = TEST_FRAME_SIZE,
		       },
		       &spectrum) == BPMA_SPECTRUM_UNSUPPORTED_CONFIGURATION,
		"zero sample rate was accepted");
	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = TEST_SAMPLE_RATE,
			       .frame_size = TEST_FRAME_SIZE - 1,
		       },
		       &spectrum) == BPMA_SPECTRUM_UNSUPPORTED_CONFIGURATION,
		"unsupported frame size was accepted");
	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = TEST_SAMPLE_RATE,
			       .frame_size = TEST_FRAME_SIZE,
		       },
		       NULL) == BPMA_SPECTRUM_INVALID_ARGUMENT,
		"null spectrum output was accepted");
	expect(bpma_spectrum_create(NULL, &spectrum) ==
			BPMA_SPECTRUM_INVALID_ARGUMENT,
		"null spectrum configuration was accepted");
	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = TEST_SAMPLE_RATE,
			       .frame_size = TEST_FRAME_SIZE,
		       },
		       &spectrum) == BPMA_SPECTRUM_OK,
		"argument spectrum creation failed");
	if (spectrum == NULL) {
		return;
	}

	expect(bpma_spectrum_process(NULL, samples, TEST_FRAME_SIZE,
		       &magnitudes,
		       &magnitude_count) == BPMA_SPECTRUM_INVALID_ARGUMENT,
		"null spectrum was accepted");
	expect(bpma_spectrum_process(spectrum, NULL, TEST_FRAME_SIZE,
		       &magnitudes,
		       &magnitude_count) == BPMA_SPECTRUM_INVALID_ARGUMENT,
		"null samples were accepted");
	expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE - 1,
		       &magnitudes,
		       &magnitude_count) == BPMA_SPECTRUM_INVALID_ARGUMENT,
		"incorrect sample count was accepted");
	expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE, NULL,
		       &magnitude_count) == BPMA_SPECTRUM_INVALID_ARGUMENT,
		"null magnitude output was accepted");
	expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE,
		       &magnitudes, NULL) == BPMA_SPECTRUM_INVALID_ARGUMENT,
		"null magnitude count was accepted");

	samples[1] = NAN;
	magnitudes = samples;
	magnitude_count = 1;
	expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE,
		       &magnitudes,
		       &magnitude_count) == BPMA_SPECTRUM_NONFINITE_DATA,
		"NaN input was accepted");
	expect(magnitudes == NULL && magnitude_count == 0,
		"failed spectrum returned magnitudes");

	expect(bpma_spectrum_sample_rate(NULL) == 0,
		"null spectrum reported a sample rate");
	expect(bpma_spectrum_frame_size(NULL) == 0,
		"null spectrum reported a frame size");
	expect(bpma_spectrum_first_bin(NULL) == 0,
		"null spectrum reported a first bin");
	expect(bpma_spectrum_magnitude_count(NULL) == 0,
		"null spectrum reported magnitudes");
	expect(bpma_spectrum_bin_frequency_hz(spectrum,
		       bpma_spectrum_magnitude_count(spectrum)) == 0.0,
		"out-of-range magnitude had a frequency");
	expect(bpma_spectrum_hann_coefficient(spectrum, TEST_FRAME_SIZE) ==
			0.0F,
		"out-of-range sample had a Hann coefficient");

	bpma_spectrum_destroy(spectrum);
	bpma_spectrum_destroy(NULL);
}

int main(void) {
	test_hann_coefficients();
	test_frequency_range();
	test_arguments_and_nonfinite_input();

	return failures == 0 ? 0 : 1;
}
