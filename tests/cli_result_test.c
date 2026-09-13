#include <sndfile.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

enum {
	TEST_SAMPLE_RATE = 8000,
	TEST_CHANNEL_COUNT = 2,
	TEST_SECONDS = 24,
	TEST_BLOCK_FRAMES = 4096,
	TEST_CAPTURE_CAPACITY = 1024,
};

enum signal_kind {
	SIGNAL_CLICKS = 0,
	SIGNAL_SILENCE,
	SIGNAL_TONE,
};

struct cli_capture {
	char output[TEST_CAPTURE_CAPACITY];
	char error[TEST_CAPTURE_CAPACITY];
	int status;
	bool completed;
};

struct signal_position {
	size_t frame;
	enum signal_kind kind;
};

struct fixture_paths {
	char click[256];
	char space[256];
	char dash[256];
	char silent[256];
	char tone[256];
	char malformed[256];
	char missing[256];
	const char *directory;
};

struct successful_run {
	char *const *arguments;
	const char *directory;
	const char *message;
};

static const double TEST_PI = 3.14159265358979323846264338327950288;
static unsigned int failures;

static void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	fputs("cli_result_test: ", stderr);
	fputs(message, stderr);
	fputc('\n', stderr);
	++failures;
}

static bool make_path(
	char *path, size_t capacity, const char *directory, const char *name) {
	const int written = snprintf(path, capacity, "%s/%s", directory, name);
	return written >= 0 && (size_t)written < capacity;
}

static float signal_sample(struct signal_position position) {
	if (position.kind == SIGNAL_SILENCE) {
		return 0.0F;
	}
	if (position.kind == SIGNAL_TONE) {
		return (float)sin(2.0 * TEST_PI * 440.0 *
				  (double)position.frame /
				  (double)TEST_SAMPLE_RATE);
	}

	const size_t first_click = TEST_SAMPLE_RATE / 2;
	const size_t period = (size_t)TEST_SAMPLE_RATE * 60 / 128;
	if (position.frame < first_click) {
		return 0.0F;
	}
	const size_t click_offset = (position.frame - first_click) % period;
	if (click_offset == 0) {
		return 1.0F;
	}
	return click_offset == 1 ? -0.5F : 0.0F;
}

static bool write_wav(const char *path, enum signal_kind kind) {
	SF_INFO info = {
		.samplerate = TEST_SAMPLE_RATE,
		.channels = TEST_CHANNEL_COUNT,
		.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT,
	};
	SNDFILE *file = sf_open(path, SFM_WRITE, &info);
	if (file == NULL) {
		return false;
	}

	float block[TEST_BLOCK_FRAMES * TEST_CHANNEL_COUNT] = {0};
	const size_t total_frames = (size_t)TEST_SAMPLE_RATE * TEST_SECONDS;
	bool success = true;
	for (size_t offset = 0; offset < total_frames;) {
		const size_t remaining = total_frames - offset;
		const size_t frame_count = remaining < TEST_BLOCK_FRAMES
						   ? remaining
						   : TEST_BLOCK_FRAMES;
		for (size_t frame = 0; frame < frame_count; ++frame) {
			const float sample =
				signal_sample((struct signal_position){
					.frame = offset + frame,
					.kind = kind,
				});
			for (size_t channel = 0; channel < TEST_CHANNEL_COUNT;
				++channel) {
				block[frame * TEST_CHANNEL_COUNT + channel] =
					sample;
			}
		}

		const sf_count_t requested = (sf_count_t)frame_count;
		if (sf_writef_float(file, block, requested) != requested) {
			success = false;
			break;
		}
		offset += frame_count;
	}

	return sf_close(file) == 0 && success;
}

static bool write_malformed(const char *path) {
	static const char content[] = "not an audio file";
	const int descriptor =
		open(path, O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
	if (descriptor < 0) {
		return false;
	}
	const ssize_t written = write(descriptor, content, sizeof(content) - 1);
	return close(descriptor) == 0 &&
	       written == (ssize_t)(sizeof(content) - 1);
}

static bool read_capture(int descriptor, char *buffer, size_t capacity) {
	size_t used = 0;
	for (;;) {
		char discard[256];
		char *destination =
			used + 1 < capacity ? &buffer[used] : discard;
		const size_t available = used + 1 < capacity
						 ? capacity - used - 1
						 : sizeof(discard);
		const ssize_t count = read(descriptor, destination, available);
		if (count > 0) {
			if (destination != discard) {
				used += (size_t)count;
			}
			continue;
		}
		if (count == 0) {
			buffer[used] = '\0';
			return true;
		}
		if (errno != EINTR) {
			buffer[used] = '\0';
			return false;
		}
	}
}

static struct cli_capture run_cli(
	char *const arguments[], const char *working_directory) {
	struct cli_capture capture = {0};
	int output_pipe[2] = {-1, -1};
	int error_pipe[2] = {-1, -1};
	if (pipe(output_pipe) != 0) {
		return capture;
	}
	if (pipe(error_pipe) != 0) {
		(void)close(output_pipe[0]);
		(void)close(output_pipe[1]);
		return capture;
	}

	const pid_t child = fork();
	if (child < 0) {
		(void)close(output_pipe[0]);
		(void)close(output_pipe[1]);
		(void)close(error_pipe[0]);
		(void)close(error_pipe[1]);
		return capture;
	}
	if (child == 0) {
		(void)close(output_pipe[0]);
		(void)close(error_pipe[0]);
		if (dup2(output_pipe[1], STDOUT_FILENO) < 0 ||
			dup2(error_pipe[1], STDERR_FILENO) < 0 ||
			close(output_pipe[1]) != 0 ||
			close(error_pipe[1]) != 0 ||
			(working_directory != NULL &&
				chdir(working_directory) != 0)) {
			_exit(126);
		}
		execv(arguments[0], arguments);
		_exit(127);
	}

	(void)close(output_pipe[1]);
	(void)close(error_pipe[1]);
	const bool output_read = read_capture(
		output_pipe[0], capture.output, sizeof(capture.output));
	const bool error_read = read_capture(
		error_pipe[0], capture.error, sizeof(capture.error));
	(void)close(output_pipe[0]);
	(void)close(error_pipe[0]);

	int wait_status = 0;
	pid_t waited = -1;
	do {
		waited = waitpid(child, &wait_status, 0);
	} while (waited < 0 && errno == EINTR);
	if (waited == child && WIFEXITED(wait_status)) {
		capture.status = WEXITSTATUS(wait_status);
		capture.completed = output_read && error_read;
	}
	return capture;
}

static bool numeric_result_is_near(const char *output, double expected) {
	char *end = NULL;
	const double value = strtod(output, &end);
	return end != output && end[0] == '\n' && end[1] == '\0' &&
	       strchr(output, '.') != NULL && isfinite(value) &&
	       fabs(value - expected) < 1.0;
}

static void expect_successful_result(const struct successful_run *run) {
	const struct cli_capture capture =
		run_cli(run->arguments, run->directory);
	expect(capture.completed && capture.status == 0 &&
			numeric_result_is_near(capture.output, 128.0) &&
			capture.error[0] == '\0',
		run->message);
}

static void test_success_paths(char *binary, struct fixture_paths *paths) {
	char *normal_arguments[] = {binary, paths->click, NULL};
	const struct successful_run normal = {
		.arguments = normal_arguments,
		.message = "128 BPM WAV did not produce one result",
	};
	expect_successful_result(&normal);

	char *space_arguments[] = {binary, paths->space, NULL};
	const struct successful_run space = {
		.arguments = space_arguments,
		.message = "file name containing spaces was not handled safely",
	};
	expect_successful_result(&space);

	char *dash_arguments[] = {binary, "--", "-click.wav", NULL};
	const struct successful_run dash = {
		.arguments = dash_arguments,
		.directory = paths->directory,
		.message = "file name beginning with a dash was not handled "
			   "safely",
	};
	expect_successful_result(&dash);
}

static void test_failure_paths(char *binary, struct fixture_paths *paths) {
	char *silent_arguments[] = {binary, paths->silent, NULL};
	const struct cli_capture silent = run_cli(silent_arguments, NULL);
	expect(silent.completed && silent.status == 4 &&
			silent.output[0] == '\0' && silent.error[0] != '\0',
		"silent WAV did not return no-tempo status");

	char *tone_arguments[] = {binary, paths->tone, NULL};
	const struct cli_capture tone = run_cli(tone_arguments, NULL);
	expect(tone.completed && tone.status == 4 && tone.output[0] == '\0' &&
			tone.error[0] != '\0',
		"non-rhythmic WAV did not return no-tempo status");

	char *malformed_arguments[] = {binary, paths->malformed, NULL};
	const struct cli_capture malformed = run_cli(malformed_arguments, NULL);
	expect(malformed.completed && malformed.status == 3 &&
			malformed.output[0] == '\0' &&
			malformed.error[0] != '\0',
		"malformed input did not return input status");

	char *missing_arguments[] = {binary, paths->missing, NULL};
	const struct cli_capture missing = run_cli(missing_arguments, NULL);
	expect(missing.completed && missing.status == 3 &&
			missing.output[0] == '\0' && missing.error[0] != '\0',
		"missing input did not return input status");

	char *usage_arguments[] = {binary, NULL};
	const struct cli_capture usage = run_cli(usage_arguments, NULL);
	expect(usage.completed && usage.status == 2 &&
			usage.output[0] == '\0' && usage.error[0] != '\0',
		"invalid invocation did not return usage status");
}

static void cleanup(const struct fixture_paths *paths) {
	(void)unlink(paths->click);
	(void)unlink(paths->space);
	(void)unlink(paths->dash);
	(void)unlink(paths->silent);
	(void)unlink(paths->tone);
	(void)unlink(paths->malformed);
	(void)rmdir(paths->directory);
}

static bool create_fixtures(struct fixture_paths *paths) {
	const char *directory = paths->directory;
	return make_path(paths->click, sizeof(paths->click), directory,
		       "click-128.wav") &&
	       make_path(paths->space, sizeof(paths->space), directory,
		       "click track 128.wav") &&
	       make_path(paths->dash, sizeof(paths->dash), directory,
		       "-click.wav") &&
	       make_path(paths->silent, sizeof(paths->silent), directory,
		       "silence.wav") &&
	       make_path(paths->tone, sizeof(paths->tone), directory,
		       "tone.wav") &&
	       make_path(paths->malformed, sizeof(paths->malformed), directory,
		       "malformed.wav") &&
	       make_path(paths->missing, sizeof(paths->missing), directory,
		       "missing.wav") &&
	       write_wav(paths->click, SIGNAL_CLICKS) &&
	       write_wav(paths->silent, SIGNAL_SILENCE) &&
	       write_wav(paths->tone, SIGNAL_TONE) &&
	       write_malformed(paths->malformed) &&
	       link(paths->click, paths->space) == 0 &&
	       link(paths->click, paths->dash) == 0;
}

int main(int argc, char *argv[]) {
	if (argc != 2) {
		fputs("cli_result_test: expected the bpma path\n", stderr);
		return 1;
	}
	char *binary = realpath(argv[1], NULL);
	if (binary == NULL) {
		fputs("cli_result_test: could not resolve the bpma path\n",
			stderr);
		return 1;
	}

	char directory[] = "/tmp/bpma-cli-XXXXXX";
	if (mkdtemp(directory) == NULL) {
		fputs("cli_result_test: could not create fixture directory\n",
			stderr);
		free(binary);
		return 1;
	}

	struct fixture_paths paths = {
		.directory = directory,
	};
	if (!create_fixtures(&paths)) {
		fputs("cli_result_test: could not create fixtures\n", stderr);
		cleanup(&paths);
		free(binary);
		return 1;
	}

	test_success_paths(binary, &paths);
	test_failure_paths(binary, &paths);
	cleanup(&paths);
	free(binary);
	return failures == 0 ? 0 : 1;
}
