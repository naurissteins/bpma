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

static void set_decoder_error(char *error, size_t capacity)
{
    const char *detail = sf_strerror(NULL);

    if (detail == NULL || detail[0] == '\0') {
        set_error(error, capacity, "could not open audio file");
        return;
    }

    if (error == NULL || capacity == 0) {
        return;
    }

    const int written = snprintf(error, capacity, "could not open audio file: %s", detail);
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
        set_decoder_error(error, error_capacity);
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

bool bpma_audio_file_close(struct bpma_audio_file *file)
{
    if (file == NULL) {
        return true;
    }

    const int close_status = sf_close(file->handle);
    free(file);
    return close_status == 0;
}
