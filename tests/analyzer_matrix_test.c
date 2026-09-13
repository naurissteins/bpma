#include "analysis/analyzer.h"
#include "audio/downmix.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
	TEST_BLOCK_FRAMES = 4096,
	TEST_MAX_CHANNELS = 2,
};

static const double TEST_EXACT_TOLERANCE = 0.02;
static unsigned int failures;

struct matrix_case {
	const char *name;
	double bpm;
	double duration_seconds;
	double phase_seconds;
	double quiet_start_seconds;
	double quiet_end_seconds;
	double gain_change_seconds;
	uint32_t sample_rate;
	size_t channel_count;
	unsigned int accent_period;
	unsigned int missing_period;
	float weak_beat_gain;
	float offbeat_gain;
	float changed_gain;
};

struct click_generator {
	const struct matrix_case *test_case;
	double period_frames;
	double phase_frames;
	uint64_t beat_frame;
	uint64_t offbeat_frame;
	uint64_t frame;
	unsigned int beat_index;
	unsigned int offbeat_index;
};

static struct matrix_case base_case(double bpm) {
	return (struct matrix_case){
		.name = "steady",
		.bpm = bpm,
		.duration_seconds = 24.0,
		.phase_seconds = 0.37,
		.quiet_start_seconds = -1.0,
		.quiet_end_seconds = -1.0,
		.gain_change_seconds = -1.0,
		.sample_rate = UINT32_C(8000),
		.channel_count = 1,
		.weak_beat_gain = 1.0F,
		.changed_gain = 1.0F,
	};
}

static uint64_t event_frame(double phase_frames, double period_frames,
	unsigned int event_index, double beat_offset) {
	return (uint64_t)llround(
		phase_frames +
		((double)event_index + beat_offset) * period_frames);
}

static void generator_init(struct click_generator *generator,
	const struct matrix_case *test_case) {
	generator->test_case = test_case;
	generator->period_frames =
		(double)test_case->sample_rate * 60.0 / test_case->bpm;
	generator->phase_frames =
		test_case->phase_seconds * (double)test_case->sample_rate;
	generator->beat_frame = event_frame(
		generator->phase_frames, generator->period_frames, 0, 0.0);
	generator->offbeat_frame = event_frame(
		generator->phase_frames, generator->period_frames, 0, 0.5);
}

static float event_value(uint64_t frame, uint64_t start, float amplitude) {
	if (frame == start) {
		return amplitude;
	}
	return frame == start + 1 ? -0.5F * amplitude : 0.0F;
}

static float section_gain(const struct matrix_case *test_case, uint64_t frame) {
	const double seconds = (double)frame / (double)test_case->sample_rate;
	if (test_case->quiet_start_seconds >= 0.0 &&
		seconds >= test_case->quiet_start_seconds &&
		seconds < test_case->quiet_end_seconds) {
		return 0.0F;
	}
	if (test_case->gain_change_seconds >= 0.0 &&
		seconds >= test_case->gain_change_seconds) {
		return test_case->changed_gain;
	}
	return 1.0F;
}

static float beat_amplitude(const struct click_generator *generator) {
	const struct matrix_case *test_case = generator->test_case;
	if (test_case->missing_period > 0 &&
		(generator->beat_index + 1) % test_case->missing_period == 0) {
		return 0.0F;
	}
	if (test_case->accent_period > 1 &&
		generator->beat_index % test_case->accent_period != 0) {
		return test_case->weak_beat_gain;
	}
	return 1.0F;
}

static void advance_events(struct click_generator *generator) {
	if (generator->frame >= generator->beat_frame + 1) {
		++generator->beat_index;
		generator->beat_frame = event_frame(generator->phase_frames,
			generator->period_frames, generator->beat_index, 0.0);
	}
	if (generator->frame >= generator->offbeat_frame + 1) {
		++generator->offbeat_index;
		generator->offbeat_frame = event_frame(generator->phase_frames,
			generator->period_frames, generator->offbeat_index,
			0.5);
	}
}

static float generator_next(struct click_generator *generator) {
	float sample = event_value(generator->frame, generator->beat_frame,
		beat_amplitude(generator));
	sample += event_value(generator->frame, generator->offbeat_frame,
		generator->test_case->offbeat_gain);
	sample *= section_gain(generator->test_case, generator->frame);
	advance_events(generator);
	++generator->frame;
	return sample;
}

static bool analyze_case(
	const struct matrix_case *test_case, struct bpm_result *result) {
	struct bpma_analyzer *analyzer = NULL;
	if (bpma_analyzer_create(test_case->sample_rate, NULL, NULL,
		    &analyzer) != BPMA_ANALYZER_OK) {
		return false;
	}

	struct click_generator generator = {0};
	generator_init(&generator, test_case);
	float interleaved[TEST_BLOCK_FRAMES * TEST_MAX_CHANNELS] = {0};
	float mono[TEST_BLOCK_FRAMES] = {0};
	const uint64_t total_frames = (uint64_t)llround(
		test_case->duration_seconds * (double)test_case->sample_rate);
	bool success = true;
	while (generator.frame < total_frames && success) {
		const uint64_t remaining = total_frames - generator.frame;
		const size_t frame_count = remaining < TEST_BLOCK_FRAMES
						   ? (size_t)remaining
						   : TEST_BLOCK_FRAMES;
		for (size_t frame = 0; frame < frame_count; ++frame) {
			const float sample = generator_next(&generator);
			interleaved[frame * test_case->channel_count] = sample;
			if (test_case->channel_count == 2) {
				interleaved[frame * test_case->channel_count +
					    1] = 0.5F * sample;
			}
		}
		success = bpma_downmix(test_case->channel_count, interleaved,
				  frame_count, mono) == BPMA_DOWNMIX_OK &&
			  bpma_analyzer_push(analyzer, mono, frame_count) ==
				  BPMA_ANALYZER_OK;
	}

	success = success &&
		  bpma_analyzer_finish(analyzer) == BPMA_ANALYZER_OK &&
		  bpma_analyzer_result(analyzer, result);
	bpma_analyzer_destroy(analyzer);
	return success;
}

static bool within_tolerance(double expected, double actual) {
	return isfinite(expected) && isfinite(actual) && expected > 0.0 &&
	       fabs(actual - expected) / expected <= TEST_EXACT_TOLERANCE;
}

static bool within_tempo_class(double expected, double actual) {
	return within_tolerance(expected, actual) ||
	       within_tolerance(expected * 0.5, actual) ||
	       within_tolerance(expected * 2.0, actual);
}

static void report_failure(const struct matrix_case *test_case,
	const struct bpm_result *result, const char *expectation) {
	fprintf(stderr,
		"analyzer_matrix_test: %s %.3f BPM at %u Hz, %zu channel(s), "
		"%.1f seconds: expected %s, got %s %.3f BPM\n",
		test_case->name, test_case->bpm, test_case->sample_rate,
		test_case->channel_count, test_case->duration_seconds,
		expectation, result->valid ? "valid" : "rejected", result->bpm);
	++failures;
}

static void expect_exact(const struct matrix_case *test_case) {
	struct bpm_result result = {0};
	if (!analyze_case(test_case, &result) || !result.valid ||
		!within_tolerance(test_case->bpm, result.bpm)) {
		report_failure(test_case, &result, "exact tempo within 2%");
	}
}

static void expect_tempo_class(const struct matrix_case *test_case) {
	struct bpm_result result = {0};
	if (!analyze_case(test_case, &result) || !result.valid ||
		!within_tempo_class(test_case->bpm, result.bpm)) {
		report_failure(test_case, &result, "the correct tempo class");
	}
}

static void test_integer_tempo_sweep(void) {
	for (unsigned int bpm = 60; bpm <= 240; ++bpm) {
		const struct matrix_case test_case = base_case((double)bpm);
		expect_exact(&test_case);
	}
}

static void test_fractional_tempos(void) {
	static const double tempos[] = {
		60.5,
		73.25,
		89.5,
		107.75,
		127.5,
		143.25,
		167.5,
		191.75,
		219.5,
		239.5,
	};
	for (size_t index = 0; index < sizeof(tempos) / sizeof(tempos[0]);
		++index) {
		const struct matrix_case test_case = base_case(tempos[index]);
		expect_exact(&test_case);
	}
}

static void test_sample_rates_and_channels(void) {
	static const uint32_t sample_rates[] = {
		UINT32_C(22050),
		UINT32_C(44100),
		UINT32_C(48000),
		UINT32_C(96000),
	};
	static const double tempos[] = {61.0, 89.5, 127.5, 173.0, 239.0};
	for (size_t rate = 0;
		rate < sizeof(sample_rates) / sizeof(sample_rates[0]); ++rate) {
		for (size_t tempo = 0;
			tempo < sizeof(tempos) / sizeof(tempos[0]); ++tempo) {
			struct matrix_case test_case = base_case(tempos[tempo]);
			test_case.name = "sample-rate/stereo";
			test_case.sample_rate = sample_rates[rate];
			test_case.channel_count = tempo % 2 == 0 ? 1 : 2;
			expect_exact(&test_case);
		}
	}
}

static void test_phases_and_lengths(void) {
	static const double phases[] = {0.0, 0.19, 0.83};
	static const double lengths[] = {10.0, 12.0, 24.0, 37.0};
	for (size_t phase = 0; phase < sizeof(phases) / sizeof(phases[0]);
		++phase) {
		for (size_t length = 0;
			length < sizeof(lengths) / sizeof(lengths[0]);
			++length) {
			struct matrix_case test_case = base_case(123.5);
			test_case.name = "phase/length";
			test_case.phase_seconds = phases[phase];
			test_case.duration_seconds = lengths[length];
			expect_exact(&test_case);
		}
	}
}

static void test_rhythmic_variations(void) {
	struct matrix_case accented = base_case(160.0);
	accented.name = "accented every fourth beat";
	accented.accent_period = 4;
	accented.weak_beat_gain = 0.3F;
	expect_tempo_class(&accented);

	struct matrix_case missing = base_case(110.0);
	missing.name = "missing every fifth beat";
	missing.missing_period = 5;
	expect_tempo_class(&missing);

	struct matrix_case offbeats = base_case(135.0);
	offbeats.name = "weak offbeats";
	offbeats.offbeat_gain = 0.35F;
	expect_tempo_class(&offbeats);

	struct matrix_case gain_change = base_case(150.0);
	gain_change.name = "gain change";
	gain_change.gain_change_seconds = 12.0;
	gain_change.changed_gain = 0.1F;
	expect_tempo_class(&gain_change);

	struct matrix_case quiet = base_case(125.0);
	quiet.name = "quiet middle section";
	quiet.duration_seconds = 36.0;
	quiet.quiet_start_seconds = 12.0;
	quiet.quiet_end_seconds = 18.0;
	expect_tempo_class(&quiet);

	struct matrix_case stereo = base_case(177.5);
	stereo.name = "stereo gain difference";
	stereo.channel_count = 2;
	expect_exact(&stereo);
}

int main(void) {
	test_integer_tempo_sweep();
	test_fractional_tempos();
	test_sample_rates_and_channels();
	test_phases_and_lengths();
	test_rhythmic_variations();
	return failures == 0 ? 0 : 1;
}
