#include "audio/downmix.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

static bool input_is_finite(const float *input, size_t sample_count)
{
    for (size_t index = 0; index < sample_count; ++index) {
        if (!isfinite(input[index])) {
            return false;
        }
    }

    return true;
}

enum bpma_downmix_status bpma_downmix(size_t channel_count, const float *input, size_t frame_count,
                                      float *mono_output)
{
    if (input == NULL || mono_output == NULL || channel_count == 0 ||
        channel_count > BPMA_DOWNMIX_MAX_CHANNELS || frame_count > SIZE_MAX / channel_count) {
        return BPMA_DOWNMIX_INVALID_ARGUMENT;
    }

    const size_t sample_count = frame_count * channel_count;
    if (!input_is_finite(input, sample_count)) {
        return BPMA_DOWNMIX_NONFINITE_INPUT;
    }

    if (channel_count == 1) {
        for (size_t frame = 0; frame < frame_count; ++frame) {
            mono_output[frame] = input[frame];
        }
        return BPMA_DOWNMIX_OK;
    }

    const double scale = 1.0 / (double)channel_count;
    for (size_t frame = 0; frame < frame_count; ++frame) {
        double average = 0.0;
        const size_t frame_offset = frame * channel_count;

        for (size_t channel = 0; channel < channel_count; ++channel) {
            average += (double)input[frame_offset + channel] * scale;
        }

        if (!isfinite(average)) {
            return BPMA_DOWNMIX_NUMERIC_FAILURE;
        }
        if (average > (double)FLT_MAX) {
            average = (double)FLT_MAX;
        } else if (average < (double)-FLT_MAX) {
            average = (double)-FLT_MAX;
        }

        mono_output[frame] = (float)average;
    }

    return BPMA_DOWNMIX_OK;
}
