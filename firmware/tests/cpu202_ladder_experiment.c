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

static int failures;

static void check(int condition, const char *name)
{
    printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
    if (!condition)
        ++failures;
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

int main(void)
{
    puts("CPU-202 experimental four-stage OTA-cascade baseline");
    puts("Host-only bilinear one-pole cascade; zero resonance; no IR3109 claim.");
    test_cutoff(0.005);
    test_cutoff(0.01);
    test_cutoff(0.02);
    test_cutoff(0.04);
    test_cutoff(0.08);

    check(cascade_mag(0.02, solve_stage_g(0.04)) >
          cascade_mag(0.02, solve_stage_g(0.01)),
          "raising cutoff increases response at a fixed frequency");

    printf("four-stage cascade experiment: %s (%d failures)\n",
           failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
