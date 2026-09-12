#include "audio/file.h"

#include <sndfile.h>

#include <stdio.h>
#include <stdlib.h>

enum {
    BPMA_AUDIO_MAX_CHANNELS = 1024,
};

struct bpma_audio_file {
    SNDFILE *handle;
    struct bpma_audio_info info;
    uint64_t frames_read;
    bool reached_eof;
    bool read_failed;
};

static void set_error(char *error, size_t capacity, const char *message)
{
    if (error == NULL || capacity == 0) {
        return;
    }

    const int written = snprintf(error, capacity, "%s", message);
    if (written < 0) {
        error[0] = '\0';
    }
}

static void set_decoder_error(SNDFILE *handle, const char *prefix, char *error, size_t capacity)
{
    const char *detail = sf_strerror(handle);

    if (detail == NULL || detail[0] == '\0') {
        set_error(error, capacity, prefix);
        return;
    }

    if (error == NULL || capacity == 0) {
        return;
    }

    const int written = snprintf(error, capacity, "%s: %s", prefix, detail);
    if (written < 0) {
        error[0] = '\0';
    }
}

static enum bpma_audio_open_status validate_info(const SF_INFO *decoder_info, char *error,
                                                 size_t error_capacity)
{
    if (decoder_info->frames == 0) {
        set_error(error, error_capacity, "audio file contains no frames");
        return BPMA_AUDIO_OPEN_EMPTY;
    }

    if (decoder_info->frames < 0 || decoder_info->samplerate <= 0 || decoder_info->channels <= 0 ||
        decoder_info->channels > BPMA_AUDIO_MAX_CHANNELS || decoder_info->format == 0) {
        set_error(error, error_capacity, "audio file has invalid stream metadata");
        return BPMA_AUDIO_OPEN_INVALID_METADATA;
    }

    return BPMA_AUDIO_OPEN_OK;
}

static void close_rejected_file(SNDFILE *handle, char *error, size_t error_capacity)
{
    if (sf_close(handle) != 0) {
        set_error(error, error_capacity, "decoder cleanup failed after rejecting audio file");
    }
}

enum bpma_audio_open_status bpma_audio_file_open(const char *path,
                                                 struct bpma_audio_file **out_file, char *error,
                                                 size_t error_capacity)
{
    if (out_file == NULL) {
        set_error(error, error_capacity, "audio output pointer is required");
        return BPMA_AUDIO_OPEN_INVALID_ARGUMENT;
    }

    *out_file = NULL;

    if (path == NULL || path[0] == '\0') {
        set_error(error, error_capacity, "audio file path is empty");
        return BPMA_AUDIO_OPEN_INVALID_ARGUMENT;
    }

    SF_INFO decoder_info = {0};
    SNDFILE *handle = sf_open(path, SFM_READ, &decoder_info);
    if (handle == NULL) {
        set_decoder_error(NULL, "could not open audio file", error, error_capacity);
        return BPMA_AUDIO_OPEN_FAILED;
    }

    const enum bpma_audio_open_status validation =
        validate_info(&decoder_info, error, error_capacity);
    if (validation != BPMA_AUDIO_OPEN_OK) {
        close_rejected_file(handle, error, error_capacity);
        return validation;
    }

    struct bpma_audio_file *file = calloc(1, sizeof(*file));
    if (file == NULL) {
        if (sf_close(handle) != 0) {
            set_error(error, error_capacity, "decoder cleanup failed after allocation failure");
        } else {
            set_error(error, error_capacity, "could not allocate audio file state");
        }
        return BPMA_AUDIO_OPEN_OUT_OF_MEMORY;
    }

    file->handle = handle;
    file->info.sample_rate = (uint32_t)decoder_info.samplerate;
    file->info.channel_count = (uint32_t)decoder_info.channels;
    file->info.frame_count = (uint64_t)decoder_info.frames;
    *out_file = file;
    set_error(error, error_capacity, "");

    return BPMA_AUDIO_OPEN_OK;
}

const struct bpma_audio_info *bpma_audio_file_info(const struct bpma_audio_file *file)
{
    if (file == NULL) {
        return NULL;
    }

    return &file->info;
}

static bool prepare_read(const struct bpma_audio_file *file, const float *samples,
                         size_t sample_capacity, size_t *out_frame_count, sf_count_t *out_requested,
                         char *error, size_t error_capacity)
{
    if (out_frame_count == NULL) {
        set_error(error, error_capacity, "decoded frame output pointer is required");
        return false;
    }

    *out_frame_count = 0;
    if (file == NULL || samples == NULL) {
        set_error(error, error_capacity, "audio file and sample buffer are required");
        return false;
    }

    const size_t channel_count = (size_t)file->info.channel_count;
    if (sample_capacity == 0 || sample_capacity % channel_count != 0) {
        set_error(error, error_capacity, "sample capacity must contain complete audio frames");
        return false;
    }

    const size_t frame_capacity = sample_capacity / channel_count;
    if ((uintmax_t)frame_capacity > (uintmax_t)SF_COUNT_MAX) {
        set_error(error, error_capacity, "requested audio frame count is too large");
        return false;
    }

    *out_requested = (sf_count_t)frame_capacity;
    return true;
}

enum bpma_audio_read_status bpma_audio_file_read(struct bpma_audio_file *file, float *samples,
                                                 size_t sample_capacity, size_t *out_frame_count,
                                                 char *error, size_t error_capacity)
{
    sf_count_t requested = 0;
    if (!prepare_read(file, samples, sample_capacity, out_frame_count, &requested, error,
                      error_capacity)) {
        return BPMA_AUDIO_READ_INVALID_ARGUMENT;
    }

    if (file->read_failed) {
        set_error(error, error_capacity, "audio decoder is in a failed state");
        return BPMA_AUDIO_READ_FAILED;
    }

    if (file->reached_eof) {
        set_error(error, error_capacity, "");
        return BPMA_AUDIO_READ_EOF;
    }

    const sf_count_t decoded = sf_readf_float(file->handle, samples, requested);
    const int decoder_error = sf_error(file->handle);

    if (decoded < 0 || decoded > requested) {
        file->read_failed = true;
        set_error(error, error_capacity, "audio decoder returned an invalid frame count");
        return BPMA_AUDIO_READ_FAILED;
    }

    if (decoder_error != SF_ERR_NO_ERROR) {
        file->read_failed = true;
        set_decoder_error(file->handle, "could not decode audio file", error, error_capacity);
        return BPMA_AUDIO_READ_FAILED;
    }

    const uint64_t decoded_frames = (uint64_t)decoded;
    if (UINT64_MAX - file->frames_read < decoded_frames) {
        file->read_failed = true;
        set_error(error, error_capacity, "decoded audio frame count overflowed");
        return BPMA_AUDIO_READ_FAILED;
    }

    const uint64_t total_frames = file->frames_read + decoded_frames;
    if (decoded < requested && total_frames < file->info.frame_count) {
        file->read_failed = true;
        set_error(error, error_capacity, "audio file ended before its advertised frame count");
        return BPMA_AUDIO_READ_FAILED;
    }

    file->frames_read = total_frames;
    *out_frame_count = (size_t)decoded;
    set_error(error, error_capacity, "");

    if (decoded < requested) {
        file->reached_eof = true;
    }

    return decoded == 0 ? BPMA_AUDIO_READ_EOF : BPMA_AUDIO_READ_DATA;
}

uint64_t bpma_audio_file_frames_read(const struct bpma_audio_file *file)
{
    return file == NULL ? 0 : file->frames_read;
}

bool bpma_audio_file_close(struct bpma_audio_file *file)
{
    if (file == NULL) {
        return true;
    }

    const int close_status = sf_close(file->handle);
    free(file);
    return close_status == 0;
}
