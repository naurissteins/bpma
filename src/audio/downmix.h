#ifndef BPMA_AUDIO_DOWNMIX_H
#define BPMA_AUDIO_DOWNMIX_H

#include <stddef.h>

enum {
    BPMA_DOWNMIX_MAX_CHANNELS = 1024,
};

enum bpma_downmix_status {
    BPMA_DOWNMIX_OK = 0,
    BPMA_DOWNMIX_INVALID_ARGUMENT,
    BPMA_DOWNMIX_NONFINITE_INPUT,
    BPMA_DOWNMIX_NUMERIC_FAILURE,
};

// input and mono_output must not overlap
enum bpma_downmix_status bpma_downmix(size_t channel_count, const float *input, size_t frame_count,
                                      float *mono_output);

#endif
