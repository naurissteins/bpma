#include "config.h"

#include "analysis/analyzer.h"
#include "analysis/tempo.h"
#include "audio/downmix.h"
#include "audio/file.h"

#include <locale.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	BPMA_EXIT_ERROR = 1,
	BPMA_EXIT_USAGE = 2,
	BPMA_EXIT_INPUT = 3,
	BPMA_EXIT_NO_TEMPO = 4,
};

enum {
	BPMA_DECODE_BLOCK_FRAMES = 4096,
};

enum processing_status {
	PROCESSING_OK = 0,
	PROCESSING_INTERNAL_ERROR,
	PROCESSING_INPUT_ERROR,
	PROCESSING_NO_TEMPO,
};

struct processing_result {
	struct bpm_result bpm;
	const char *message;
	enum processing_status status;
};

struct cli_options {
	const char *path;
	double minimum_bpm;
	double maximum_bpm;
	bool range_requested;
};

static void print_error(const char *message) {
	fputs("bpma: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
}

static void print_help(FILE *stream) {
	fputs("Usage: bpma [--min-bpm BPM] [--max-bpm BPM] [--] FILE\n"
	      "       bpma [--help | --version]\n"
	      "\n"
	      "Estimate the global tempo of an audio file.\n"
	      "\n"
	      "On success, print one BPM value to standard output.\n"
	      "\n"
	      "  --min-bpm BPM  lowest BPM to report (default 60)\n"
	      "  --max-bpm BPM  highest BPM to report (default 240)\n"
	      "\n"
	      "A range halves or doubles the estimate until it fits.\n"
	      "Use '--' before a file name that matches an option.\n",
		stream);
}

static struct processing_result processing_error(
	enum processing_status status, const char *message) {
	return (struct processing_result){
		.message = message,
		.status = status,
	};
}

static const char *analyzer_error(enum bpma_analyzer_status status) {
	if (status == BPMA_ANALYZER_OK) {
		return NULL;
	}
	if (status == BPMA_ANALYZER_ANALYSIS_FAILED) {
		return "could not calculate a finite tempo result";
	}
	if (status == BPMA_ANALYZER_ENVELOPE_LIMIT) {
		return "audio exceeds the six-hour analysis limit";
	}
	if (status == BPMA_ANALYZER_OUT_OF_MEMORY) {
		return "could not allocate analysis storage";
	}
	return "could not analyze audio samples";
}

static struct processing_result finish_analysis(
	struct bpma_analyzer *analyzer) {
	const enum bpma_analyzer_status status = bpma_analyzer_finish(analyzer);
	const char *message = analyzer_error(status);
	if (message != NULL) {
		return processing_error(PROCESSING_INTERNAL_ERROR, message);
	}

	struct bpm_result result = {0};
	if (!bpma_analyzer_result(analyzer, &result)) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"could not retrieve the tempo result");
	}
	if (!result.valid) {
		return processing_error(
			PROCESSING_NO_TEMPO, "no reliable tempo found");
	}
	if (!isfinite(result.bpm)) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"analyzer produced an invalid tempo result");
	}

	return (struct processing_result){
		.bpm = result,
		.status = PROCESSING_OK,
	};
}

static struct processing_result decode_all(struct bpma_audio_file *file,
	struct bpma_analyzer *analyzer, float *samples, size_t sample_capacity,
	float *mono, size_t channel_count, char *error, size_t error_capacity) {
	for (;;) {
		size_t frame_count = 0;
		const enum bpma_audio_read_status status =
			bpma_audio_file_read(file, samples, sample_capacity,
				&frame_count, error, error_capacity);

		if (status == BPMA_AUDIO_READ_EOF) {
			return finish_analysis(analyzer);
		}
		if (status != BPMA_AUDIO_READ_DATA) {
			return processing_error(PROCESSING_INPUT_ERROR,
				error[0] == '\0' ? "could not decode audio file"
						 : error);
		}

		const enum bpma_downmix_status downmix_status =
			bpma_downmix(channel_count, samples, frame_count, mono);
		if (downmix_status == BPMA_DOWNMIX_NONFINITE_INPUT) {
			return processing_error(PROCESSING_INPUT_ERROR,
				"audio file contains non-finite samples");
		}
		if (downmix_status != BPMA_DOWNMIX_OK) {
			return processing_error(PROCESSING_INTERNAL_ERROR,
				"could not convert audio file to mono");
		}

		const enum bpma_analyzer_status analyzer_status =
			bpma_analyzer_push(analyzer, mono, frame_count);
		const char *message = analyzer_error(analyzer_status);
		if (message != NULL) {
			return processing_error(
				PROCESSING_INTERNAL_ERROR, message);
		}
	}
}

static struct processing_result process_blocks(
	struct bpma_audio_file *audio_file, struct bpma_analyzer *analyzer,
	size_t channel_count, char *error, size_t error_capacity) {
	if (channel_count > SIZE_MAX / BPMA_DECODE_BLOCK_FRAMES) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"audio decode buffer size overflowed");
	}

	const size_t sample_capacity = channel_count * BPMA_DECODE_BLOCK_FRAMES;
	if (sample_capacity > SIZE_MAX / sizeof(float)) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"audio decode buffer size overflowed");
	}

	float *samples = malloc(sample_capacity * sizeof(*samples));
	if (samples == NULL) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"could not allocate audio decode buffer");
	}

	float *mono = malloc(BPMA_DECODE_BLOCK_FRAMES * sizeof(*mono));
	if (mono == NULL) {
		free(samples);
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"could not allocate mono audio buffer");
	}

	const struct processing_result result =
		decode_all(audio_file, analyzer, samples, sample_capacity, mono,
			channel_count, error, error_capacity);
	free(mono);
	free(samples);
	return result;
}

static struct processing_result process_audio_file(
	struct bpma_audio_file *audio_file, const struct bpma_audio_info *info,
	char *error, size_t error_capacity) {
	if (info == NULL) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"decoder returned no audio stream information");
	}
	if (info->channel_count == 0 ||
		info->channel_count > BPMA_DOWNMIX_MAX_CHANNELS) {
		return processing_error(PROCESSING_INPUT_ERROR,
			"audio channel count is unsupported");
	}

	struct bpma_analyzer *analyzer = NULL;
	const enum bpma_analyzer_status create_status =
		bpma_analyzer_create(info->sample_rate, NULL, NULL, &analyzer);
	if (create_status == BPMA_ANALYZER_UNSUPPORTED_SAMPLE_RATE) {
		return processing_error(PROCESSING_INPUT_ERROR,
			"audio sample rate is unsupported");
	}
	if (create_status != BPMA_ANALYZER_OK) {
		return processing_error(PROCESSING_INTERNAL_ERROR,
			"could not create audio analyzer");
	}

	const struct processing_result result = process_blocks(audio_file,
		analyzer, (size_t)info->channel_count, error, error_capacity);
	bpma_analyzer_destroy(analyzer);
	return result;
}

static int exit_status(enum processing_status status) {
	if (status == PROCESSING_INPUT_ERROR) {
		return BPMA_EXIT_INPUT;
	}
	if (status == PROCESSING_NO_TEMPO) {
		return BPMA_EXIT_NO_TEMPO;
	}
	return status == PROCESSING_OK ? 0 : BPMA_EXIT_ERROR;
}

static int analyze_audio_file(const struct cli_options *options) {
	struct bpma_audio_file *audio_file = NULL;
	char error[256] = {0};
	const enum bpma_audio_open_status open_status = bpma_audio_file_open(
		options->path, &audio_file, error, sizeof(error));

	if (open_status != BPMA_AUDIO_OPEN_OK) {
		print_error(
			error[0] == '\0' ? "could not open audio file" : error);
		return open_status == BPMA_AUDIO_OPEN_OUT_OF_MEMORY
			       ? BPMA_EXIT_ERROR
			       : BPMA_EXIT_INPUT;
	}

	struct processing_result result = process_audio_file(audio_file,
		bpma_audio_file_info(audio_file), error, sizeof(error));
	const bool closed = bpma_audio_file_close(audio_file);
	if (!closed) {
		if (result.message != NULL) {
			print_error(result.message);
		}
		print_error("could not close audio file");
		return BPMA_EXIT_ERROR;
	}

	if (result.status != PROCESSING_OK) {
		print_error(result.message);
		return exit_status(result.status);
	}
	if (options->range_requested &&
		!bpma_result_fit_range(&result.bpm, options->minimum_bpm,
			options->maximum_bpm)) {
		print_error("no reliable tempo fits the requested BPM range");
		return BPMA_EXIT_NO_TEMPO;
	}

	if (printf("%.1f\n", result.bpm.bpm) < 0 || fflush(stdout) == EOF) {
		print_error("could not write tempo result");
		return BPMA_EXIT_ERROR;
	}
	return 0;
}

// Accepts "NAME VALUE" and "NAME=VALUE", with a NULL value when it is missing
static bool match_option(
	const char *name, char *argv[], int *index, const char **out_value) {
	const char *argument = argv[*index];
	const size_t length = strlen(name);
	if (strncmp(argument, name, length) != 0) {
		return false;
	}
	if (argument[length] == '=') {
		*out_value = &argument[length + 1];
		return true;
	}
	if (argument[length] != '\0') {
		return false;
	}
	*out_value = argv[*index + 1];
	if (*out_value != NULL) {
		++*index;
	}
	return true;
}

static bool parse_bpm(const char *value, double *out_bpm) {
	if (value == NULL) {
		return false;
	}
	char *end = NULL;
	const double bpm = strtod(value, &end);
	if (end == value || *end != '\0' || !isfinite(bpm) || bpm <= 0.0) {
		return false;
	}
	*out_bpm = bpm;
	return true;
}

// Returns NULL on success or a usage diagnostic
static const char *parse_options(
	int argc, char *argv[], struct cli_options *options) {
	bool options_ended = false;
	for (int index = 1; index < argc; ++index) {
		const char *value = NULL;
		if (!options_ended && strcmp(argv[index], "--") == 0) {
			options_ended = true;
		} else if (!options_ended &&
			   match_option("--min-bpm", argv, &index, &value)) {
			if (!parse_bpm(value, &options->minimum_bpm)) {
				return "--min-bpm requires a positive number";
			}
			options->range_requested = true;
		} else if (!options_ended &&
			   match_option("--max-bpm", argv, &index, &value)) {
			if (!parse_bpm(value, &options->maximum_bpm)) {
				return "--max-bpm requires a positive number";
			}
			options->range_requested = true;
		} else if (options->path == NULL) {
			options->path = argv[index];
		} else {
			return "expected one audio file";
		}
	}
	if (options->path == NULL) {
		return "expected one audio file";
	}
	if (options->minimum_bpm >= options->maximum_bpm) {
		return "minimum BPM must be below maximum BPM "
		       "(defaults are 60 and 240)";
	}
	return NULL;
}

int main(int argc, char *argv[]) {
	if (setlocale(LC_NUMERIC, "C") == NULL) {
		print_error(
			"could not select locale-independent numeric output");
		return BPMA_EXIT_ERROR;
	}

	if (argc == 2 && (strcmp(argv[1], "--help") == 0 ||
				 strcmp(argv[1], "-h") == 0)) {
		print_help(stdout);
		return 0;
	}

	if (argc == 2 && (strcmp(argv[1], "--version") == 0 ||
				 strcmp(argv[1], "-V") == 0)) {
		printf("bpma %s\n", BPMA_VERSION);
		return 0;
	}

	struct cli_options options = {
		.minimum_bpm = BPMA_TEMPO_DEFAULT_MINIMUM_BPM,
		.maximum_bpm = BPMA_TEMPO_DEFAULT_MAXIMUM_BPM,
	};
	const char *usage_error = parse_options(argc, argv, &options);
	if (usage_error != NULL) {
		print_error(usage_error);
		fputs("Try 'bpma --help' for more information.\n", stderr);
		return BPMA_EXIT_USAGE;
	}

	return analyze_audio_file(&options);
}
