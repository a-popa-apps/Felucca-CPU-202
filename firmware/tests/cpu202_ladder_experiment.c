/* SPDX-License-Identifier: GPL-3.0-only
 * CPU-202 experimental four-stage OTA-cascade reference.
 *
 * This is a host-only topology experiment, not production DSP and not a
 * component-accurate IR3109 model. It establishes a zero-resonance four-pole
 * baseline before resonance feedback and fixed-point implementation are
 * considered. Each stage is a bilinear one-pole low-pass; its coefficient is
 * calibrated so the four-stage cascade is -3 dB at the requested cutoff.
 */
#include <math.h>
#include <stdint.h>
#include <complex.h>
#include <stdio.h>
#include <stdlib.h>

#define PI 3.14159265358979323846
#define STAGES 4

typedef struct {
    double x1;
    double y1;
} onepole_state_t;

static double onepole_mag(double f, double g)
{
    double w = 2.0 * PI * f;
    double nr = 2.0 * g * cos(w * 0.5);
    double dr = (1.0 + g) + (g - 1.0) * cos(w);
    double di = -(g - 1.0) * sin(w);
    return fabs(nr) / hypot(dr, di);
}

static double solve_stage_g(double cutoff)
{
    const double target = pow(0.5, 1.0 / 8.0);
    double lo = 1e-9, hi = 1024.0;
    int i;
    for (i = 0; i < 96; ++i) {
        double mid = 0.5 * (lo + hi);
        if (onepole_mag(cutoff, mid) < target)
            lo = mid;
        else
            hi = mid;
    }
    return 0.5 * (lo + hi);
}

static double cascade_mag(double f, double g)
{
    double m = onepole_mag(f, g);
    return m * m * m * m;
}

/* Close a negative-feedback loop around the four-stage cascade. The
 * (1 + resonance) output factor preserves unity DC gain. This is a useful
 * feedback experiment, not a transistor-level IR3109 ladder equation. */
static double cascade_feedback_mag(double f, double g, double resonance)
{
    double w = 2.0 * PI * f;
    double complex z1 = cexp(-I * w);
    double complex h1 = g * (1.0 + z1) /
                        (1.0 + g - (1.0 - g) * z1);
    double complex h = h1 * h1 * h1 * h1;
    return cabs((1.0 + resonance) * h / (1.0 + resonance * h));
}

static double cascade_sample(double input, double g,
                             onepole_state_t state[STAGES])
{
    int i;
    double x = input;
    for (i = 0; i < STAGES; ++i) {
        double y = (g * (x + state[i].x1) +
                    (1.0 - g) * state[i].y1) / (1.0 + g);
        state[i].x1 = x;
        state[i].y1 = y;
        x = y;
    }
    return x;
}


/* Exact per-sample solution for the algebraic feedback loop. Each bilinear
 * one-pole has direct term d=g/(1+g); propagating the four stored state terms
 * gives y = d^4*x + b. Solve y = d^4*(input - r*y) + b before updating the
 * cascade, avoiding an artificial one-sample feedback delay. */
static double cascade_feedback_sample(double input, double g, double resonance,
                                      onepole_state_t state[STAGES])
{
    double d = g / (1.0 + g);
    double c0 = (g * state[0].x1 + (1.0 - g) * state[0].y1) / (1.0 + g);
    double c1 = (g * state[1].x1 + (1.0 - g) * state[1].y1) / (1.0 + g);
    double c2 = (g * state[2].x1 + (1.0 - g) * state[2].y1) / (1.0 + g);
    double c3 = (g * state[3].x1 + (1.0 - g) * state[3].y1) / (1.0 + g);
    double d2 = d * d;
    double d3 = d2 * d;
    double d4 = d2 * d2;
    double b = d3 * c0 + d2 * c1 + d * c2 + c3;
    double raw = (d4 * input + b) / (1.0 + resonance * d4);
    double filtered = cascade_sample(input - resonance * raw, g, state);
    return (1.0 + resonance) * filtered;
}

static int failures;

static void check(int condition, const char *name)
{
    printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
    if (!condition)
        ++failures;
}

typedef struct {
    int32_t x1;
    int32_t y1;
} fixed_onepole_state_t;

static int32_t fixed_onepole_sample(int32_t input, int32_t bq15, int32_t aq15,
                                    fixed_onepole_state_t *state)
{
    int64_t acc = (int64_t)bq15 * (input + state->x1) +
                  (int64_t)aq15 * state->y1;
    /* Symmetric rounding avoids a large low-cutoff gain error from C's
     * truncation-toward-zero when the feedback term dominates each sample. */
    acc += acc >= 0 ? 16384 : -16384;
    int32_t output = (int32_t)(acc / 32768);
    state->x1 = input;
    state->y1 = output;
    return output;
}

static int32_t fixed_cascade_sample(int32_t input, int32_t bq15, int32_t aq15,
                                    fixed_onepole_state_t state[STAGES])
{
    int i;
    int32_t x = input;
    for (i = 0; i < STAGES; ++i)
        x = fixed_onepole_sample(x, bq15, aq15, &state[i]);
    return x;
}

static double fixed_cascade_mag(double f, int32_t bq15, int32_t aq15)
{
    double w = 2.0 * PI * f;
    double complex z1 = cexp(-I * w);
    double b = (double)bq15 / 32768.0;
    double a = (double)aq15 / 32768.0;
    double complex h1 = b * (1.0 + z1) / (1.0 - a * z1);
    return pow(cabs(h1), STAGES);
}

/* Host-side Q15 feasibility check for the intended FM-1 fixed-point path.
 * Coefficients are generated from the calibrated floating-point reference;
 * the sample loop itself uses integer state and 64-bit accumulators only. */
static void test_fixed_point_cascade(double cutoff_hz)
{
    const double sample_rate = 44100.0;
    double cutoff = cutoff_hz / sample_rate;
    double g = solve_stage_g(cutoff);
    int32_t bq15 = (int32_t)lrint((g / (1.0 + g)) * 32768.0);
    int32_t aq15 = (int32_t)lrint(((1.0 - g) / (1.0 + g)) * 32768.0);
    double response = fixed_cascade_mag(cutoff, bq15, aq15);
    fixed_onepole_state_t state[STAGES] = {{0}};
    uint32_t i;
    uint64_t input_energy = 0, output_energy = 0;
    int32_t peak = 0;

    for (i = 0; i < 48000u; ++i) {
        double phase = 2.0 * PI * cutoff * (double)i;
        int32_t input = (int32_t)lrint(12000.0 * sin(phase));
        int32_t output = fixed_cascade_sample(input, bq15, aq15, state);
        if (i >= 24000u) {
            input_energy += (uint64_t)((int64_t)input * input);
            output_energy += (uint64_t)((int64_t)output * output);
        }
        if (output > peak) peak = output;
        if (output < -peak) peak = -output;
    }

    {
        double measured = sqrt((double)output_energy / (double)input_energy);
        printf("  Q15 fc=%6.1fHz b=%5d a=%6d |H(fc)|=%.6f measured=%.6f peak=%ld\n",
               cutoff_hz, bq15, aq15, response, measured, (long)peak);
        check(response > 0.695 && response < 0.719,
              "Q15 coefficient quantisation preserves the -3 dB cutoff");
        check(measured > 0.66 && measured < 0.76 && peak < 20000,
              "Q15 four-stage render is stable and matches the reference response");
    }
}


static void test_cutoff(double cutoff)
{
    double g = solve_stage_g(cutoff);
    double at_cutoff = cascade_mag(cutoff, g);
    double at_8x = cascade_mag(cutoff * 8.0, g);
    double at_16x = cascade_mag(cutoff * 16.0, g);
    onepole_state_t state[STAGES] = {{0}};
    double peak = 0.0, tail = 0.0;
    int n;

    for (n = 0; n < 16384; ++n) {
        double y = cascade_sample(n == 0 ? 1.0 : 0.0, g, state);
        if (fabs(y) > peak)
            peak = fabs(y);
        if (n >= 15872)
            tail += fabs(y);
    }

    printf("  fc=%.4f stage_g=%.8f |H(fc)|=%.6f |H(8fc)|=%.6f "
           "|H(16fc)|=%.8f impulse_peak=%.6f tail=%.3e\n",
           cutoff, g, at_cutoff, at_8x, at_16x, peak, tail);

    check(at_cutoff > 0.700 && at_cutoff < 0.714,
          "four-stage cascade is calibrated to -3 dB at requested cutoff");
    if (cutoff <= 0.02)
        check(at_16x < at_8x * 0.08,
              "high-frequency asymptote approaches a four-pole roll-off");
    else
        check(cascade_mag(cutoff * 2.0, g) < at_cutoff,
              "response attenuates above the requested cutoff");
    check(peak > 0.0 && peak < 1.0 && tail < 1e-8,
          "zero-resonance impulse response is bounded and decays");
}


static void test_resonance_feedback(void)
{
    const double cutoff = 0.02;
    const double resonance = 0.95;
    double g = solve_stage_g(cutoff);
    double base_at_cutoff = cascade_mag(cutoff, g);
    double resonant_at_cutoff = cascade_feedback_mag(cutoff, g, resonance);
    double dc = cascade_feedback_mag(0.0, g, resonance);
    double max_response = 0.0, peak_frequency = 0.0;
    onepole_state_t state[STAGES] = {{0}};
    double impulse_peak = 0.0, tail = 0.0;
    int i, n;

    for (i = 1; i <= 6000; ++i) {
        double f = (0.08 * i) / 6000.0;
        double response = cascade_feedback_mag(f, g, resonance);
        if (response > max_response) {
            max_response = response;
            peak_frequency = f;
        }
    }

    for (n = 0; n < 16384; ++n) {
        double y = cascade_feedback_sample(n == 0 ? 1.0 : 0.0,
                                           g, resonance, state);
        if (fabs(y) > impulse_peak)
            impulse_peak = fabs(y);
        if (n >= 15872)
            tail += fabs(y);
    }

    printf("  feedback r=%.2f fc=%.4f |H(fc)|=%.6f -> %.6f "
           "peak=%.6f at %.5f impulse_peak=%.6f tail=%.3e\n",
           resonance, cutoff, base_at_cutoff, resonant_at_cutoff,
           max_response, peak_frequency, impulse_peak, tail);

    check(fabs(cascade_feedback_mag(cutoff, g, 0.0) - base_at_cutoff) < 1e-12,
          "zero feedback exactly preserves the four-stage baseline");
    check(fabs(dc - 1.0) < 1e-12,
          "feedback compensation preserves unity DC gain");
    check(resonant_at_cutoff > base_at_cutoff * 1.5 &&
          max_response > 1.15 && peak_frequency > cutoff,
          "feedback creates a measurable, tunable resonant peak");
    check(impulse_peak > 0.0 && impulse_peak < 1.5 && tail < 1e-8,
          "high-resonance feedback impulse remains bounded and decays");
}

int main(void)
{
    puts("CPU-202 experimental four-stage OTA-cascade baseline");
    puts("Host-only bilinear one-pole cascade; zero resonance; no IR3109 claim.");
    test_cutoff(0.005);
    test_cutoff(0.01);
    test_cutoff(0.02);
    test_cutoff(0.04);
    test_cutoff(0.08);
    test_resonance_feedback();

    puts("\\nQ15 fixed-point feasibility sweep (44.1 kHz FM-1 sample rate):");
    test_fixed_point_cascade(10.0);
    test_fixed_point_cascade(100.0);
    test_fixed_point_cascade(1000.0);
    test_fixed_point_cascade(10000.0);
    test_fixed_point_cascade(16000.0);

    check(cascade_mag(0.02, solve_stage_g(0.04)) >
          cascade_mag(0.02, solve_stage_g(0.01)),
          "raising cutoff increases response at a fixed frequency");

    printf("four-stage cascade experiment: %s (%d failures)\n",
           failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
