#include "config.h"

#include "audio/downmix.h"
#include "audio/file.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    BPMA_EXIT_ERROR = 1,
    BPMA_EXIT_USAGE = 2,
};

enum {
    BPMA_DECODE_BLOCK_FRAMES = 4096,
};

static void print_error(const char *message)
{
    fputs("bpma: ", stderr);
    fputs(message, stderr);
    fputc('\n', stderr);
}

static void print_help(FILE *stream)
{
    fputs("Usage: bpma FILE\n"
          "       bpma [--help | --version]\n"
          "\n"
          "Estimate the tempo of an audio file.\n"
          "\n"
          "Audio analysis is not implemented in this bootstrap build.\n",
          stream);
}

static const char *decode_all(struct bpma_audio_file *file, float *samples, size_t sample_capacity,
                              float *mono, size_t channel_count, char *error, size_t error_capacity)
{
    for (;;) {
        size_t frame_count = 0;
        const enum bpma_audio_read_status status = bpma_audio_file_read(
            file, samples, sample_capacity, &frame_count, error, error_capacity);

        if (status == BPMA_AUDIO_READ_EOF) {
            return NULL;
        }
        if (status != BPMA_AUDIO_READ_DATA) {
            return error[0] == '\0' ? "could not decode audio file" : error;
        }

        const enum bpma_downmix_status downmix_status =
            bpma_downmix(channel_count, samples, frame_count, mono);
        if (downmix_status == BPMA_DOWNMIX_NONFINITE_INPUT) {
            return "audio file contains non-finite samples";
        }
        if (downmix_status != BPMA_DOWNMIX_OK) {
            return "could not convert audio file to mono";
        }
    }
}

static const char *process_audio_file(struct bpma_audio_file *audio_file, size_t channel_count,
                                      char *error, size_t error_capacity)
{
    if (channel_count == 0 || channel_count > BPMA_DOWNMIX_MAX_CHANNELS ||
        channel_count > SIZE_MAX / BPMA_DECODE_BLOCK_FRAMES) {
        return "audio channel count is too large";
    }

    const size_t sample_capacity = channel_count * BPMA_DECODE_BLOCK_FRAMES;
    if (sample_capacity > SIZE_MAX / sizeof(float)) {
        return "audio decode buffer size overflowed";
    }

    float *samples = malloc(sample_capacity * sizeof(*samples));
    if (samples == NULL) {
        return "could not allocate audio decode buffer";
    }

    float *mono = malloc(BPMA_DECODE_BLOCK_FRAMES * sizeof(*mono));
    if (mono == NULL) {
        free(samples);
        return "could not allocate mono audio buffer";
    }

    const char *decode_error = decode_all(audio_file, samples, sample_capacity, mono, channel_count,
                                          error, error_capacity);
    free(mono);
    free(samples);

    return decode_error;
}

static int decode_audio_file(const char *path)
{
    struct bpma_audio_file *audio_file = NULL;
    char error[256] = {0};
    const enum bpma_audio_open_status open_status =
        bpma_audio_file_open(path, &audio_file, error, sizeof(error));

    if (open_status != BPMA_AUDIO_OPEN_OK) {
        print_error(error[0] == '\0' ? "could not open audio file" : error);
        return BPMA_EXIT_ERROR;
    }

    const struct bpma_audio_info *info = bpma_audio_file_info(audio_file);
    const size_t channel_count = info == NULL ? 0 : (size_t)info->channel_count;
    const char *decode_error = process_audio_file(audio_file, channel_count, error, sizeof(error));
    const bool closed = bpma_audio_file_close(audio_file);

    if (decode_error != NULL) {
        print_error(decode_error);
        if (!closed) {
            print_error("could not close audio file");
        }
        return BPMA_EXIT_ERROR;
    }

    if (!closed) {
        print_error("could not close audio file");
        return BPMA_EXIT_ERROR;
    }

    print_error("audio file decoded successfully; BPM analysis is not implemented yet");
    return BPMA_EXIT_ERROR;
}

int main(int argc, char *argv[])
{
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        print_help(stdout);
        return 0;
    }

    if (argc == 2 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0)) {
        printf("bpma %s\n", BPMA_VERSION);
        return 0;
    }

    if (argc != 2) {
        fputs("bpma: expected one audio file\n", stderr);
        fputs("Try 'bpma --help' for more information.\n", stderr);
        return BPMA_EXIT_USAGE;
    }

    return decode_audio_file(argv[1]);
}
