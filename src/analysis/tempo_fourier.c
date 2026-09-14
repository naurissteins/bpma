#include "analysis/tempo_fourier.h"

#include <float.h>
#include <math.h>

static const double BPMA_TEMPO_FOURIER_TAU = 6.283185307179586476925286766559;
static const double BPMA_TEMPO_FOURIER_ROUNDOFF = 128.0 * DBL_EPSILON;

static bool update_phase(double step_real, double step_imag, double *phase_real,
	double *phase_imag) {
	const double next_real =
		*phase_real * step_real - *phase_imag * step_imag;
	const double next_imag =
		*phase_imag * step_real + *phase_real * step_imag;
	if (!isfinite(next_real) || !isfinite(next_imag)) {
		return false;
	}
	*phase_real = next_real;
	*phase_imag = next_imag;
	return true;
}

static bool normalize_phase(double *phase_real, double *phase_imag) {
	const double magnitude = hypot(*phase_real, *phase_imag);
	if (!isfinite(magnitude) || magnitude <= 0.0) {
		return false;
	}
	*phase_real /= magnitude;
	*phase_imag /= magnitude;
	return isfinite(*phase_real) && isfinite(*phase_imag);
}

bool bpma_tempo_fourier_score(
	const float *envelope, size_t count, double lag, float *out_score) {
	if (envelope == NULL || out_score == NULL || count == 0 ||
		!isfinite(lag) || lag < 1.0) {
		return false;
	}

	const double angle = BPMA_TEMPO_FOURIER_TAU / lag;
	const double step_real = cos(angle);
	const double step_imag = -sin(angle);
	double phase_real = 1.0;
	double phase_imag = 0.0;
	double coefficient_real = 0.0;
	double coefficient_imag = 0.0;
	double total = 0.0;
	for (size_t index = 0; index < count; ++index) {
		const double value = (double)envelope[index];
		if (!isfinite(value) || value < 0.0) {
			return false;
		}
		coefficient_real += value * phase_real;
		coefficient_imag += value * phase_imag;
		total += value;
		if (!isfinite(coefficient_real) ||
			!isfinite(coefficient_imag) || !isfinite(total) ||
			!update_phase(step_real, step_imag, &phase_real,
				&phase_imag)) {
			return false;
		}
		if ((index & 255U) == 255U &&
			!normalize_phase(&phase_real, &phase_imag)) {
			return false;
		}
	}

	if (total == 0.0) {
		*out_score = 0.0F;
		return true;
	}
	const double score = hypot(coefficient_real, coefficient_imag) / total;
	if (!isfinite(score) || score < 0.0 ||
		score > 1.0 + BPMA_TEMPO_FOURIER_ROUNDOFF) {
		return false;
	}
	*out_score = (float)fmin(1.0, score);
	return true;
}
