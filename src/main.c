#include "config.h"

#include "analysis/analyzer.h"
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

static void print_error(const char *message) {
	fputs("bpma: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
}

static void print_help(FILE *stream) {
	fputs("Usage: bpma [--] FILE\n"
	      "       bpma [--help | --version]\n"
	      "\n"
	      "Estimate the global tempo of an audio file.\n"
	      "\n"
	      "On success, print one BPM value to standard output.\n"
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

static int analyze_audio_file(const char *path) {
	struct bpma_audio_file *audio_file = NULL;
	char error[256] = {0};
	const enum bpma_audio_open_status open_status =
		bpma_audio_file_open(path, &audio_file, error, sizeof(error));

	if (open_status != BPMA_AUDIO_OPEN_OK) {
		print_error(
			error[0] == '\0' ? "could not open audio file" : error);
		return open_status == BPMA_AUDIO_OPEN_OUT_OF_MEMORY
			       ? BPMA_EXIT_ERROR
			       : BPMA_EXIT_INPUT;
	}

	const struct processing_result result = process_audio_file(audio_file,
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

	if (printf("%.1f\n", result.bpm.bpm) < 0 || fflush(stdout) == EOF) {
		print_error("could not write tempo result");
		return BPMA_EXIT_ERROR;
	}
	return 0;
}

static const char *parse_file_path(int argc, char *argv[]) {
	if (argc == 2) {
		return argv[1];
	}
	if (argc == 3 && strcmp(argv[1], "--") == 0) {
		return argv[2];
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

	const char *path = parse_file_path(argc, argv);
	if (path == NULL) {
		fputs("bpma: expected one audio file\n", stderr);
		fputs("Try 'bpma --help' for more information.\n", stderr);
		return BPMA_EXIT_USAGE;
	}

	return analyze_audio_file(path);
}
