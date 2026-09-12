#include "audio/file.h"

#include <sndfile.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static unsigned int failures;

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

static bool write_wav(const char *path, size_t frame_count)
{
    static const float samples[] = {
        0.0F, 0.0F, 0.25F, -0.25F, 0.5F, -0.5F, 0.75F, -0.75F,
    };

    SF_INFO info = {
        .samplerate = 48000,
        .channels = 2,
        .format = SF_FORMAT_WAV | SF_FORMAT_PCM_16,
    };

    SNDFILE *file = sf_open(path, SFM_WRITE, &info);
    if (file == NULL) {
        return false;
    }

    bool success = frame_count <= 4;
    if (success && frame_count > 0) {
        const sf_count_t requested = (sf_count_t)frame_count;
        success = sf_writef_float(file, samples, requested) == requested;
    }

    return sf_close(file) == 0 && success;
}

static void test_valid_wav(void)
{
    char path[] = "/tmp/bpma-valid-XXXXXX";
    if (!reserve_temp_path(path)) {
        expect(false, "could not reserve valid WAV path");
        return;
    }

    expect(write_wav(path, 4), "could not create valid WAV fixture");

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
        expect(info->channel_count == UINT32_C(2), "channel count did not match");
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
    if (!reserve_temp_path(path)) {
        expect(false, "could not reserve empty WAV path");
        return;
    }

    expect(write_wav(path, 0), "could not create empty WAV fixture");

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

    expect(descriptor >= 0, "could not create malformed fixture");
    if (descriptor < 0) {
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

static void test_invalid_arguments(void)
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
    expect(bpma_audio_file_close(NULL), "null file close failed");
}

int main(void)
{
    test_valid_wav();
    test_missing_file();
    test_empty_wav();
    test_malformed_file();
    test_invalid_arguments();

    return failures == 0 ? 0 : 1;
}
