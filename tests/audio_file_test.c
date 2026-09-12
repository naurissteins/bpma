#include "audio/downmix.h"
#include "audio/file.h"

#include <sndfile.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
    TEST_CHANNELS = 2,
    TEST_FRAMES = 7,
    TEST_SAMPLE_COUNT = TEST_CHANNELS * TEST_FRAMES,
    TEST_BLOCK_CAPACITY = 16,
    TEST_OUTPUT_CAPACITY = 32,
};

static const float test_samples[TEST_SAMPLE_COUNT] = {
    0.0F, 0.25F, -0.25F, 0.5F,    -0.5F,  0.75F,   -0.75F,
    1.0F, -1.0F, 0.125F, -0.125F, 0.375F, -0.375F, 0.625F,
};

static unsigned int failures;

struct decoded_audio {
    float samples[TEST_OUTPUT_CAPACITY];
    float mono[TEST_OUTPUT_CAPACITY];
    size_t sample_count;
    size_t mono_count;
    size_t data_calls;
    size_t last_data_frames;
    uint64_t tracked_frames;
};

struct test_wav_spec {
    const float *samples;
    size_t frame_count;
    int channel_count;
    int subtype;
};

static void expect(bool condition, const char *message)
{
    if (condition) {
        return;
    }

    fputs("audio_file_test: ", stderr);
    fputs(message, stderr);
    fputc('\n', stderr);
    ++failures;
}

static bool reserve_temp_path(char *path)
{
    const int descriptor = mkstemp(path);
    if (descriptor < 0) {
        return false;
    }

    if (close(descriptor) != 0) {
        (void)unlink(path);
        return false;
    }

    return true;
}

static bool write_wav(const char *path, const struct test_wav_spec *spec)
{
    if ((uintmax_t)spec->frame_count > (uintmax_t)SF_COUNT_MAX ||
        (spec->frame_count > 0 && spec->samples == NULL)) {
        return false;
    }

    SF_INFO info = {
        .samplerate = 48000,
        .channels = spec->channel_count,
        .format = SF_FORMAT_WAV | spec->subtype,
    };

    SNDFILE *file = sf_open(path, SFM_WRITE, &info);
    if (file == NULL) {
        return false;
    }

    bool success = true;
    if (spec->frame_count > 0) {
        const sf_count_t requested = (sf_count_t)spec->frame_count;
        success = sf_writef_float(file, spec->samples, requested) == requested;
    }

    return sf_close(file) == 0 && success;
}

static bool create_test_wav(char *path, int subtype)
{
    const struct test_wav_spec spec = {
        .samples = test_samples,
        .frame_count = TEST_FRAMES,
        .channel_count = TEST_CHANNELS,
        .subtype = subtype,
    };

    return reserve_temp_path(path) && write_wav(path, &spec);
}

static bool append_decoded_block(struct decoded_audio *decoded, const float *block,
                                 size_t frame_count)
{
    const size_t sample_count = frame_count * TEST_CHANNELS;
    if (sample_count > TEST_OUTPUT_CAPACITY - decoded->sample_count ||
        frame_count > TEST_OUTPUT_CAPACITY - decoded->mono_count) {
        return false;
    }

    float mono[TEST_BLOCK_CAPACITY] = {0};
    if (bpma_downmix(TEST_CHANNELS, block, frame_count, mono) != BPMA_DOWNMIX_OK) {
        return false;
    }

    memcpy(&decoded->samples[decoded->sample_count], block, sample_count * sizeof(float));
    memcpy(&decoded->mono[decoded->mono_count], mono, frame_count * sizeof(float));
    decoded->sample_count += sample_count;
    decoded->mono_count += frame_count;
    return true;
}

static void test_valid_wav(void)
{
    static const float mono_samples[] = {0.0F, 0.25F, -0.25F, 0.5F};
    char path[] = "/tmp/bpma-valid-XXXXXX";
    const struct test_wav_spec spec = {
        .samples = mono_samples,
        .frame_count = 4,
        .channel_count = 1,
        .subtype = SF_FORMAT_PCM_16,
    };
    if (!reserve_temp_path(path) || !write_wav(path, &spec)) {
        expect(false, "could not create valid WAV fixture");
        return;
    }

    struct bpma_audio_file *file = NULL;
    char error[256] = {0};
    const enum bpma_audio_open_status status =
        bpma_audio_file_open(path, &file, error, sizeof(error));

    expect(status == BPMA_AUDIO_OPEN_OK, "valid WAV did not open");
    expect(file != NULL, "valid WAV returned no file state");

    const struct bpma_audio_info *info = bpma_audio_file_info(file);
    expect(info != NULL, "valid WAV returned no metadata");
    if (info != NULL) {
        expect(info->sample_rate == UINT32_C(48000), "sample rate did not match");
        expect(info->channel_count == UINT32_C(1), "channel count did not match");
        expect(info->frame_count == UINT64_C(4), "frame count did not match");
    }

    expect(bpma_audio_file_close(file), "valid WAV did not close cleanly");
    expect(unlink(path) == 0, "could not remove valid WAV fixture");
}

static void test_missing_file(void)
{
    char path[] = "/tmp/bpma-missing-XXXXXX";
    if (!reserve_temp_path(path)) {
        expect(false, "could not reserve missing-file path");
        return;
    }

    expect(unlink(path) == 0, "could not prepare missing-file path");

    struct bpma_audio_file *file = NULL;
    char error[256] = {0};
    const enum bpma_audio_open_status status =
        bpma_audio_file_open(path, &file, error, sizeof(error));

    expect(status == BPMA_AUDIO_OPEN_FAILED, "missing file returned wrong status");
    expect(file == NULL, "missing file returned file state");
    expect(error[0] != '\0', "missing file returned no diagnostic");
}

static void test_empty_wav(void)
{
    char path[] = "/tmp/bpma-empty-XXXXXX";
    const struct test_wav_spec spec = {
        .samples = NULL,
        .frame_count = 0,
        .channel_count = TEST_CHANNELS,
        .subtype = SF_FORMAT_PCM_16,
    };
    if (!reserve_temp_path(path) || !write_wav(path, &spec)) {
        expect(false, "could not create empty WAV fixture");
        return;
    }

    struct bpma_audio_file *file = NULL;
    char error[256] = {0};
    const enum bpma_audio_open_status status =
        bpma_audio_file_open(path, &file, error, sizeof(error));

    expect(status == BPMA_AUDIO_OPEN_EMPTY, "empty WAV returned wrong status");
    expect(file == NULL, "empty WAV returned file state");
    expect(error[0] != '\0', "empty WAV returned no diagnostic");
    expect(unlink(path) == 0, "could not remove empty WAV fixture");
}

static void test_malformed_file(void)
{
    static const char payload[] = "not audio";
    char path[] = "/tmp/bpma-malformed-XXXXXX";
    const int descriptor = mkstemp(path);

    if (descriptor < 0) {
        expect(false, "could not create malformed fixture");
        return;
    }

    const ssize_t written = write(descriptor, payload, sizeof(payload) - 1);
    expect(written == (ssize_t)(sizeof(payload) - 1), "could not write malformed fixture");
    expect(close(descriptor) == 0, "could not close malformed fixture");

    struct bpma_audio_file *file = NULL;
    char error[256] = {0};
    const enum bpma_audio_open_status status =
        bpma_audio_file_open(path, &file, error, sizeof(error));

    expect(status == BPMA_AUDIO_OPEN_FAILED, "malformed file returned wrong status");
    expect(file == NULL, "malformed file returned file state");
    expect(error[0] != '\0', "malformed file returned no diagnostic");
    expect(unlink(path) == 0, "could not remove malformed fixture");
}

static bool decode_with_block_size(const char *path, size_t block_frames,
                                   struct decoded_audio *decoded)
{
    struct bpma_audio_file *file = NULL;
    char error[256] = {0};
    if (bpma_audio_file_open(path, &file, error, sizeof(error)) != BPMA_AUDIO_OPEN_OK) {
        return false;
    }

    float block[TEST_BLOCK_CAPACITY] = {0};
    bool success = block_frames > 0 && block_frames <= TEST_BLOCK_CAPACITY / TEST_CHANNELS;
    const size_t sample_capacity = success ? block_frames * TEST_CHANNELS : 0;

    while (success) {
        size_t frame_count = 0;
        const enum bpma_audio_read_status status =
            bpma_audio_file_read(file, block, sample_capacity, &frame_count, error, sizeof(error));

        if (status == BPMA_AUDIO_READ_EOF) {
            size_t repeated_count = 1;
            success = bpma_audio_file_read(file, block, sample_capacity, &repeated_count, error,
                                           sizeof(error)) == BPMA_AUDIO_READ_EOF &&
                      repeated_count == 0;
            break;
        }

        if (status != BPMA_AUDIO_READ_DATA || frame_count == 0) {
            success = false;
            break;
        }

        if (!append_decoded_block(decoded, block, frame_count)) {
            success = false;
            break;
        }

        ++decoded->data_calls;
        decoded->last_data_frames = frame_count;
    }

    decoded->tracked_frames = bpma_audio_file_frames_read(file);
    return bpma_audio_file_close(file) && success;
}

static void expect_decoded_samples(const struct decoded_audio *decoded, const char *message)
{
    expect(decoded->sample_count == TEST_SAMPLE_COUNT, message);
    if (decoded->sample_count != TEST_SAMPLE_COUNT) {
        return;
    }

    for (size_t index = 0; index < TEST_SAMPLE_COUNT; ++index) {
        expect(decoded->samples[index] == test_samples[index], message);
    }
}

static bool decoded_samples_equal(const struct decoded_audio *left,
                                  const struct decoded_audio *right)
{
    if (left->sample_count != right->sample_count) {
        return false;
    }

    for (size_t index = 0; index < left->sample_count; ++index) {
        if (left->samples[index] != right->samples[index]) {
            return false;
        }
    }

    return true;
}

static bool decoded_mono_equal(const struct decoded_audio *left, const struct decoded_audio *right)
{
    if (left->mono_count != right->mono_count) {
        return false;
    }

    for (size_t index = 0; index < left->mono_count; ++index) {
        if (left->mono[index] != right->mono[index]) {
            return false;
        }
    }

    return true;
}

static void test_incremental_decoding(void)
{
    char path[] = "/tmp/bpma-decode-XXXXXX";
    if (!create_test_wav(path, SF_FORMAT_FLOAT)) {
        expect(false, "could not create decode fixture");
        return;
    }

    struct decoded_audio one_frame = {0};
    struct decoded_audio three_frames = {0};
    struct decoded_audio seven_frames = {0};

    expect(decode_with_block_size(path, 1, &one_frame), "one-frame decoding failed");
    expect(decode_with_block_size(path, 3, &three_frames), "three-frame decoding failed");
    expect(decode_with_block_size(path, 7, &seven_frames), "seven-frame decoding failed");

    expect_decoded_samples(&one_frame, "one-frame samples changed");
    expect_decoded_samples(&three_frames, "three-frame samples changed");
    expect_decoded_samples(&seven_frames, "seven-frame samples changed");
    expect(decoded_samples_equal(&one_frame, &three_frames), "block size changed decoded samples");
    expect(decoded_samples_equal(&one_frame, &seven_frames), "full-block decoding changed samples");
    expect(decoded_mono_equal(&one_frame, &three_frames), "block size changed mono samples");
    expect(decoded_mono_equal(&one_frame, &seven_frames),
           "full-block decoding changed mono samples");
    expect(three_frames.data_calls == 3, "final short read call count did not match");
    expect(three_frames.last_data_frames == 1, "final short read size did not match");
    expect(three_frames.tracked_frames == (uint64_t)TEST_FRAMES,
           "tracked decoded frame count did not match");
    expect(unlink(path) == 0, "could not remove decode fixture");
}

static void test_read_arguments(void)
{
    char path[] = "/tmp/bpma-read-args-XXXXXX";
    if (!create_test_wav(path, SF_FORMAT_FLOAT)) {
        expect(false, "could not create read-argument fixture");
        return;
    }

    struct bpma_audio_file *file = NULL;
    char error[128] = {0};
    expect(bpma_audio_file_open(path, &file, error, sizeof(error)) == BPMA_AUDIO_OPEN_OK,
           "could not open read-argument fixture");

    float samples[4] = {0};
    size_t frame_count = 1;
    expect(bpma_audio_file_read(NULL, samples, 4, &frame_count, error, sizeof(error)) ==
                   BPMA_AUDIO_READ_INVALID_ARGUMENT &&
               frame_count == 0,
           "null file read was not rejected");
    expect(bpma_audio_file_read(file, NULL, 4, &frame_count, error, sizeof(error)) ==
               BPMA_AUDIO_READ_INVALID_ARGUMENT,
           "null sample buffer was not rejected");
    expect(bpma_audio_file_read(file, samples, 0, &frame_count, error, sizeof(error)) ==
               BPMA_AUDIO_READ_INVALID_ARGUMENT,
           "zero sample capacity was not rejected");
    expect(bpma_audio_file_read(file, samples, 3, &frame_count, error, sizeof(error)) ==
               BPMA_AUDIO_READ_INVALID_ARGUMENT,
           "partial-frame capacity was not rejected");
    expect(bpma_audio_file_read(file, samples, 4, NULL, error, sizeof(error)) ==
               BPMA_AUDIO_READ_INVALID_ARGUMENT,
           "null frame output was not rejected");
    expect(bpma_audio_file_frames_read(file) == 0, "invalid reads consumed frames");

    expect(bpma_audio_file_close(file), "read-argument fixture did not close cleanly");
    expect(unlink(path) == 0, "could not remove read-argument fixture");
}

static void test_truncated_after_open(void)
{
    char path[] = "/tmp/bpma-truncated-XXXXXX";
    if (!create_test_wav(path, SF_FORMAT_PCM_16)) {
        expect(false, "could not create truncated fixture");
        return;
    }

    struct bpma_audio_file *file = NULL;
    char error[128] = {0};
    expect(bpma_audio_file_open(path, &file, error, sizeof(error)) == BPMA_AUDIO_OPEN_OK,
           "could not open truncated fixture");
    expect(truncate(path, 0) == 0, "could not truncate opened fixture");

    float samples[4] = {0};
    size_t frame_count = 1;
    expect(bpma_audio_file_read(file, samples, 4, &frame_count, error, sizeof(error)) ==
                   BPMA_AUDIO_READ_FAILED &&
               frame_count == 0,
           "truncated input appeared successful");
    expect(bpma_audio_file_read(file, samples, 4, &frame_count, error, sizeof(error)) ==
               BPMA_AUDIO_READ_FAILED,
           "decoder failure was not stable");
    expect(bpma_audio_file_frames_read(file) == 0, "failed read advanced frame count");

    expect(bpma_audio_file_close(file), "truncated fixture did not close cleanly");
    expect(unlink(path) == 0, "could not remove truncated fixture");
}

static void test_invalid_open_arguments(void)
{
    struct bpma_audio_file *file = NULL;
    char error[64] = {0};

    expect(bpma_audio_file_open(NULL, &file, error, sizeof(error)) ==
               BPMA_AUDIO_OPEN_INVALID_ARGUMENT,
           "null path returned wrong status");
    expect(file == NULL, "null path returned file state");
    expect(bpma_audio_file_open("", &file, error, sizeof(error)) ==
               BPMA_AUDIO_OPEN_INVALID_ARGUMENT,
           "empty path returned wrong status");
    expect(file == NULL, "empty path returned file state");
    expect(bpma_audio_file_open("unused", NULL, error, sizeof(error)) ==
               BPMA_AUDIO_OPEN_INVALID_ARGUMENT,
           "null output pointer returned wrong status");
    expect(bpma_audio_file_info(NULL) == NULL, "null file returned metadata");
    expect(bpma_audio_file_frames_read(NULL) == 0, "null file returned decoded frames");
    expect(bpma_audio_file_close(NULL), "null file close failed");
}

int main(void)
{
    test_valid_wav();
    test_missing_file();
    test_empty_wav();
    test_malformed_file();
    test_incremental_decoding();
    test_read_arguments();
    test_truncated_after_open();
    test_invalid_open_arguments();

    return failures == 0 ? 0 : 1;
}
