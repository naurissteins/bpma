#ifndef BPMA_AUDIO_FILE_H
#define BPMA_AUDIO_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum bpma_audio_open_status {
    BPMA_AUDIO_OPEN_OK = 0,
    BPMA_AUDIO_OPEN_INVALID_ARGUMENT,
    BPMA_AUDIO_OPEN_FAILED,
    BPMA_AUDIO_OPEN_EMPTY,
    BPMA_AUDIO_OPEN_INVALID_METADATA,
    BPMA_AUDIO_OPEN_OUT_OF_MEMORY,
};

enum bpma_audio_read_status {
    BPMA_AUDIO_READ_DATA = 0,
    BPMA_AUDIO_READ_EOF,
    BPMA_AUDIO_READ_INVALID_ARGUMENT,
    BPMA_AUDIO_READ_FAILED,
};

struct bpma_audio_info {
    uint32_t sample_rate;
    uint32_t channel_count;
    uint64_t frame_count;
};

struct bpma_audio_file;

enum bpma_audio_open_status bpma_audio_file_open(const char *path,
                                                 struct bpma_audio_file **out_file, char *error,
                                                 size_t error_capacity);

const struct bpma_audio_info *bpma_audio_file_info(const struct bpma_audio_file *file);

// sample_capacity counts float elements, not interleaved frames
enum bpma_audio_read_status bpma_audio_file_read(struct bpma_audio_file *file, float *samples,
                                                 size_t sample_capacity, size_t *out_frame_count,
                                                 char *error, size_t error_capacity);

uint64_t bpma_audio_file_frames_read(const struct bpma_audio_file *file);

bool bpma_audio_file_close(struct bpma_audio_file *file);

#endif
