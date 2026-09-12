#include "config.h"

#include <stdio.h>
#include <string.h>

enum {
    BPMA_EXIT_ERROR = 1,
    BPMA_EXIT_USAGE = 2,
};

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

    fputs("bpma: audio analysis is not implemented yet\n", stderr);
    return BPMA_EXIT_ERROR;
}
