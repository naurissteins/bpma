#include "analysis/spectrum.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
	TEST_MAX_FRAME_SIZE = 8192,
	TEST_FRAME_SIZE = 2048,
	TEST_SAMPLE_RATE = 48000,
	TEST_TONE_BIN = 64,
};

static const float TEST_PI = 3.14159265358979323846F;
static unsigned int failures;

struct sine_spec {
	size_t frame_size;
	uint32_t sample_rate;
	double frequency_hz;
	float amplitude;
};

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}

	fputs("spectrum_test: ", stderr);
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

static void fill_sine(float *samples, struct sine_spec spec) {
	for (size_t index = 0; index < spec.frame_size; ++index) {
		samples[index] =
			spec.amplitude *
			sinf(2.0F * TEST_PI * (float)spec.frequency_hz *
				(float)index / (float)spec.sample_rate);
	}
}

static size_t find_peak_bin(const struct bpma_spectrum *spectrum,
	const float *magnitudes, size_t magnitude_count) {
	size_t peak_index = 0;
	for (size_t index = 1; index < magnitude_count; ++index) {
		if (magnitudes[index] > magnitudes[peak_index]) {
			peak_index = index;
		}
	}
	return bpma_spectrum_first_bin(spectrum) + peak_index;
}

static void test_known_tone_at_common_rates(void) {
	static const struct {
		uint32_t sample_rate;
		size_t expected_bin;
	} cases[] = {
		{UINT32_C(44100), 20},
		{UINT32_C(48000), 19},
	};
	float samples[TEST_FRAME_SIZE] = {0};

	for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]);
		++index) {
		struct bpma_spectrum *spectrum = NULL;
		expect(create_spectrum(
			       (struct bpma_spectrum_config){
				       .sample_rate = cases[index].sample_rate,
				       .frame_size = TEST_FRAME_SIZE,
			       },
			       &spectrum) == BPMA_SPECTRUM_OK,
			"known-tone spectrum creation failed");
		if (spectrum == NULL) {
			continue;
		}

		fill_sine(samples,
			(struct sine_spec){
				.frame_size = TEST_FRAME_SIZE,
				.sample_rate = cases[index].sample_rate,
				.frequency_hz = 440.0,
				.amplitude = 1.0F,
			});
		const float *magnitudes = NULL;
		size_t magnitude_count = 0;
		expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE,
			       &magnitudes,
			       &magnitude_count) == BPMA_SPECTRUM_OK,
			"known-tone spectrum failed");
		expect(magnitudes != NULL && find_peak_bin(spectrum, magnitudes,
						     magnitude_count) ==
						     cases[index].expected_bin,
			"440 Hz tone peaked in the wrong bin");

		bpma_spectrum_destroy(spectrum);
	}
}

static void test_scaling_and_leakage(void) {
	float samples[TEST_FRAME_SIZE] = {0};
	struct bpma_spectrum *spectrum = NULL;
	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = TEST_SAMPLE_RATE,
			       .frame_size = TEST_FRAME_SIZE,
		       },
		       &spectrum) == BPMA_SPECTRUM_OK,
		"scaling spectrum creation failed");
	if (spectrum == NULL) {
		return;
	}

	const double frequency_hz = (double)TEST_TONE_BIN *
				    (double)TEST_SAMPLE_RATE /
				    (double)TEST_FRAME_SIZE;
	const size_t tone_index =
		TEST_TONE_BIN - bpma_spectrum_first_bin(spectrum);
	const float *magnitudes = NULL;
	size_t magnitude_count = 0;

	fill_sine(samples, (struct sine_spec){
				   .frame_size = TEST_FRAME_SIZE,
				   .sample_rate = TEST_SAMPLE_RATE,
				   .frequency_hz = frequency_hz,
				   .amplitude = 0.25F,
			   });
	expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE,
		       &magnitudes, &magnitude_count) == BPMA_SPECTRUM_OK,
		"quarter-amplitude spectrum failed");
	const float quarter_magnitude = magnitudes[tone_index];

	fill_sine(samples, (struct sine_spec){
				   .frame_size = TEST_FRAME_SIZE,
				   .sample_rate = TEST_SAMPLE_RATE,
				   .frequency_hz = frequency_hz,
				   .amplitude = 0.75F,
			   });
	expect(bpma_spectrum_process(spectrum, samples, TEST_FRAME_SIZE,
		       &magnitudes, &magnitude_count) == BPMA_SPECTRUM_OK,
		"three-quarter-amplitude spectrum failed");
	const float three_quarter_magnitude = magnitudes[tone_index];

	expect(close_to(quarter_magnitude, 0.25, 0.001),
		"coherent-gain normalization did not preserve amplitude");
	expect(close_to(
		       three_quarter_magnitude / quarter_magnitude, 3.0, 0.001),
		"spectrum magnitude was not linear in amplitude");

	float largest_distant_magnitude = 0.0F;
	for (size_t index = 0; index < magnitude_count; ++index) {
		const size_t bin = bpma_spectrum_first_bin(spectrum) + index;
		if (bin + 1 < TEST_TONE_BIN || bin > TEST_TONE_BIN + 1) {
			if (magnitudes[index] > largest_distant_magnitude) {
				largest_distant_magnitude = magnitudes[index];
			}
		}
		expect(isfinite(magnitudes[index]) && magnitudes[index] >= 0.0F,
			"spectrum contained an invalid magnitude");
	}
	expect(largest_distant_magnitude < three_quarter_magnitude * 0.001F,
		"Hann-windowed tone leaked into distant bins");

	bpma_spectrum_destroy(spectrum);
}

static void test_scaling_across_frame_sizes(void) {
	static const struct {
		uint32_t sample_rate;
		size_t frame_size;
	} cases[] = {
		{UINT32_C(8000), 256},
		{UINT32_C(16000), 512},
		{UINT32_C(22050), 1024},
		{UINT32_C(48000), 2048},
		{UINT32_C(96000), 4096},
		{UINT32_C(192000), 8192},
	};
	float samples[TEST_MAX_FRAME_SIZE] = {0};

	for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]);
		++index) {
		struct bpma_spectrum *spectrum = NULL;
		expect(create_spectrum(
			       (struct bpma_spectrum_config){
				       .sample_rate = cases[index].sample_rate,
				       .frame_size = cases[index].frame_size,
			       },
			       &spectrum) == BPMA_SPECTRUM_OK,
			"frame-size scaling spectrum creation failed");
		if (spectrum == NULL) {
			continue;
		}

		const size_t tone_bin = 8;
		const double frequency_hz = (double)tone_bin *
					    (double)cases[index].sample_rate /
					    (double)cases[index].frame_size;
		fill_sine(samples,
			(struct sine_spec){
				.frame_size = cases[index].frame_size,
				.sample_rate = cases[index].sample_rate,
				.frequency_hz = frequency_hz,
				.amplitude = 0.5F,
			});
		const float *magnitudes = NULL;
		size_t magnitude_count = 0;
		expect(bpma_spectrum_process(spectrum, samples,
			       cases[index].frame_size, &magnitudes,
			       &magnitude_count) == BPMA_SPECTRUM_OK,
			"frame-size scaling spectrum failed");
		const size_t tone_index =
			tone_bin - bpma_spectrum_first_bin(spectrum);
		expect(magnitudes != NULL && tone_index < magnitude_count &&
				close_to(magnitudes[tone_index], 0.5, 0.001),
			"magnitude scaling changed with frame size");

		bpma_spectrum_destroy(spectrum);
	}
}

static void test_nyquist_scaling(void) {
	float samples[256] = {0};
	for (size_t index = 0; index < 256; ++index) {
		samples[index] = index % 2 == 0 ? 1.0F : -1.0F;
	}

	struct bpma_spectrum *spectrum = NULL;
	expect(create_spectrum(
		       (struct bpma_spectrum_config){
			       .sample_rate = UINT32_C(8000),
			       .frame_size = 256,
		       },
		       &spectrum) == BPMA_SPECTRUM_OK,
		"Nyquist spectrum creation failed");
	if (spectrum == NULL) {
		return;
	}

	const float *magnitudes = NULL;
	size_t magnitude_count = 0;
	expect(bpma_spectrum_process(spectrum, samples, 256, &magnitudes,
		       &magnitude_count) == BPMA_SPECTRUM_OK,
		"Nyquist spectrum failed");
	expect(close_to(magnitudes[magnitude_count - 1], 1.0, 0.0001),
		"Nyquist magnitude was doubled");
	bpma_spectrum_destroy(spectrum);
}

int main(void) {
	test_known_tone_at_common_rates();
	test_scaling_and_leakage();
	test_scaling_across_frame_sizes();
	test_nyquist_scaling();

	return failures == 0 ? 0 : 1;
}
