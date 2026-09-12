#include "audio/downmix.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

static unsigned int failures;

static void expect(bool condition, const char *message)
{
    if (condition) {
        return;
    }

    fputs("audio_downmix_test: ", stderr);
    fputs(message, stderr);
    fputc('\n', stderr);
    ++failures;
}

static bool near(float actual, float expected)
{
    double difference = (double)actual - (double)expected;
    if (difference < 0.0) {
        difference = -difference;
    }

    return difference <= 1.0e-6;
}

static void expect_samples(const float *actual, const float *expected, size_t sample_count,
                           const char *message)
{
    for (size_t index = 0; index < sample_count; ++index) {
        expect(near(actual[index], expected[index]), message);
    }
}

static void test_mono_copy(void)
{
    static const float input[] = {-1.0F, -0.25F, 0.0F, 0.5F, 1.0F};
    float output[5] = {0};

    expect(bpma_downmix(1, input, 5, output) == BPMA_DOWNMIX_OK, "mono input was rejected");
    expect_samples(output, input, 5, "mono input changed");
}

static void test_stereo_average(void)
{
    static const float input[] = {
        1.0F, -1.0F, 0.5F, 0.25F, -0.5F, -0.25F, 0.75F, 0.25F,
    };
    static const float expected[] = {0.0F, 0.375F, -0.375F, 0.5F};
    float output[4] = {0};

    expect(bpma_downmix(2, input, 4, output) == BPMA_DOWNMIX_OK, "stereo input was rejected");
    expect_samples(output, expected, 4, "stereo average did not match");
}

static void test_multichannel_average(void)
{
    static const float input[] = {
        0.25F, 0.5F, 0.75F, 1.0F, -1.0F, -0.5F, 0.5F, 1.0F,
    };
    static const float expected[] = {0.625F, 0.0F};
    float output[2] = {0};

    expect(bpma_downmix(4, input, 2, output) == BPMA_DOWNMIX_OK, "multichannel input was rejected");
    expect_samples(output, expected, 2, "multichannel average did not match");
}

static void test_maximum_channel_count(void)
{
    float input[BPMA_DOWNMIX_MAX_CHANNELS] = {0};
    for (size_t channel = 0; channel < BPMA_DOWNMIX_MAX_CHANNELS; ++channel) {
        input[channel] = channel % 2 == 0 ? FLT_MAX : -FLT_MAX;
    }

    float output = 1.0F;
    expect(bpma_downmix(BPMA_DOWNMIX_MAX_CHANNELS, input, 1, &output) == BPMA_DOWNMIX_OK,
           "maximum channel count was rejected");
    expect(isfinite(output) && near(output, 0.0F),
           "maximum channel accumulation was not finite and bounded");
}

static void test_nonfinite_rejection(void)
{
    static const float invalid_inputs[][4] = {
        {0.25F, 0.75F, NAN, 0.0F},
        {0.25F, 0.75F, INFINITY, 0.0F},
        {0.25F, 0.75F, -INFINITY, 0.0F},
    };

    for (size_t index = 0; index < 3; ++index) {
        float output[2] = {0.75F, -0.75F};
        expect(bpma_downmix(2, invalid_inputs[index], 2, output) == BPMA_DOWNMIX_NONFINITE_INPUT,
               "non-finite input was accepted");
        expect(output[0] == 0.75F && output[1] == -0.75F, "rejected input modified output");
    }
}

static void test_arguments(void)
{
    float input[2] = {0};
    float output = 0.0F;

    expect(bpma_downmix(1, NULL, 1, &output) == BPMA_DOWNMIX_INVALID_ARGUMENT,
           "null input was accepted");
    expect(bpma_downmix(1, input, 1, NULL) == BPMA_DOWNMIX_INVALID_ARGUMENT,
           "null output was accepted");
    expect(bpma_downmix(0, input, 1, &output) == BPMA_DOWNMIX_INVALID_ARGUMENT,
           "zero channels were accepted");
    expect(bpma_downmix(BPMA_DOWNMIX_MAX_CHANNELS + 1, input, 1, &output) ==
               BPMA_DOWNMIX_INVALID_ARGUMENT,
           "excessive channels were accepted");
    expect(bpma_downmix(2, input, SIZE_MAX, &output) == BPMA_DOWNMIX_INVALID_ARGUMENT,
           "overflowing sample count was accepted");
}

static void test_chunk_invariance(void)
{
    static const float input[] = {
        1.0F, 0.0F, 0.5F, -0.5F, 0.25F, 0.75F, -1.0F, 0.5F,
    };
    float whole[4] = {0};
    float chunked[4] = {0};

    expect(bpma_downmix(2, input, 4, whole) == BPMA_DOWNMIX_OK, "whole-block downmix failed");
    expect(bpma_downmix(2, input, 1, chunked) == BPMA_DOWNMIX_OK, "first downmix chunk failed");
    expect(bpma_downmix(2, &input[2], 3, &chunked[1]) == BPMA_DOWNMIX_OK,
           "second downmix chunk failed");
    expect_samples(chunked, whole, 4, "chunk size changed mono samples");
}

int main(void)
{
    test_mono_copy();
    test_stereo_average();
    test_multichannel_average();
    test_maximum_channel_count();
    test_nonfinite_rejection();
    test_arguments();
    test_chunk_invariance();

    return failures == 0 ? 0 : 1;
}
