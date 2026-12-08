/* SPDX-License-Identifier: GPL-3.0-only
 * CPU202 standalone DSP regression tests.
 *
 * Reuses the Felucca-Engines host and generated tables, but does not alter
 * its six-engine golden output or the upstream submodule.
 */
#define main engines_host_main
#include "../engines/tests/fe_host.c"
#undef main

static uint64_t cpu202_filter_clamp_hits;

static void cpu202_test_state_hit(int32_t state)
{
    if (state == 150000 || state == -150000)
        cpu202_filter_clamp_hits++;
}

#define CPU202_FILTER_STATE_HIT(state) cpu202_test_state_hit(state)
#ifndef CPU202_EXPERIMENT_MAPPING
#define CPU202_EXPERIMENT_MAPPING 2
#endif
#define CPU202_RESONANCE_MAX 39321
#define CPU202_FILTER_STATE_HIT(state) cpu202_test_state_hit(state)
/* Engine source is included below after the experimental mapping override. */
/* SPDX-License-Identifier: GPL-3.0-only
 * CPU-202: mono oscillator and fourth-order TPT low-pass approximation.
 *
 * The filter is a digital engineering approximation, not a component-accurate
 * Roland IR3109/BA662 model. Its response still needs comparison with reference
 * hardware before calling this an MC-202 recreation.
 */
/* Test builds may count state-limit hits; production builds compile this out. */
#ifndef CPU202_FILTER_STATE_HIT
#define CPU202_FILTER_STATE_HIT(state) ((void)0)
#endif

static const char *const N_CPU202_WAVE[] = {"SAW", "PULSE"};

static void cpu202_note_on(track_t *t, voice_t *v)
{
    (void)t;
    /* Preserve filter memory on legato/retrigger; initialise phase only when
       the host starts a fresh voice. */
    if (!v->ph[0])
        v->ph[0] = 0;
    if (!v->ph[1])
        v->ph[1] = 0x80000000u;
}

/* Two TPT-SVF sections form a fourth-order Butterworth low-pass.
 * Their Q values (0.5412 and 1.3065) produce a maximally-flat 4-pole
 * response at zero resonance. A bounded global feedback path supplies the
 * resonant emphasis; output gain compensates the DC loss from feedback.
 *
 * This is a bounded digital approximation, not a component-level
 * IR3109/BA662 circuit model. */
#define CPU202_K_BUTTERWORTH_1 7560 /* 1 / 0.5412, Q12 */
#define CPU202_K_BUTTERWORTH_2 3135 /* 1 / 1.3065, Q12 */
#define CPU202_RESONANCE_MAX   39321 /* legacy 1.20 Q15 scaling */

static inline int32_t cpu202_resonance(int32_t value)
{
#if CPU202_EXPERIMENT_MAPPING == 2
    /* Quadratic rise, capped at the tested clamp-free RES 96 coefficient.
     * Values above 96 retain the maximum safe tested feedback level. */
    if (value > 96)
        value = 96;
    return (int32_t)(((int64_t)value * value * CPU202_RESONANCE_MAX +
                      (127ll * 127ll / 2)) / (127ll * 127ll));
#elif CPU202_EXPERIMENT_MAPPING == 3
    /* Piecewise mapping: linear lower range, then a soft ceiling. */
    if (value <= 80)
        return (value * CPU202_RESONANCE_MAX * 80 + (127 * 80 / 2)) /
               (127 * 80);
    return (int32_t)(CPU202_RESONANCE_MAX / 2 +
           ((int64_t)(value - 80) * CPU202_RESONANCE_MAX / 2) / (127 - 80));
#else
    return (value * CPU202_RESONANCE_MAX + 63) / 127;
#endif
}

static inline void cpu202_filter_coeff(tsvf_t *a, tsvf_t *b,
                                       int32_t cutoff)
{
    tsvf_coef_k(a, cutoff, CPU202_K_BUTTERWORTH_1);
    tsvf_coef_k(b, cutoff, CPU202_K_BUTTERWORTH_2);
}

static inline int32_t cpu202_filter_sample(int32_t input,
                                           const tsvf_t *a,
                                           const tsvf_t *b,
                                           int32_t *s1, int32_t *s2,
                                           int32_t *s3, int32_t *s4,
                                           int32_t resonance)
{
    int32_t feedback = (int32_t)(((int64_t)*s4 * resonance) >> 15);
    int32_t x = clamp(input - feedback, -120000, 120000);
    int32_t y = tsvf_lp(a, x, s1, s2);
    CPU202_FILTER_STATE_HIT(*s1);
    CPU202_FILTER_STATE_HIT(*s2);
    y = tsvf_lp(b, y, s3, s4);
    CPU202_FILTER_STATE_HIT(*s3);
    CPU202_FILTER_STATE_HIT(*s4);
    /* Preserve low-frequency level as resonance increases. */
    y = (int32_t)(((int64_t)y * (32768 + resonance)) >> 15);
    return softclip(y);
}

static void cpu202_render(track_t *t, voice_t *v, int32_t *out, uint32_t n,
                          const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t i, ph = v->ph[0], subph = v->ph[1];
    uint32_t inc = m->inc;
    uint32_t subinc = inc >> 1;
    uint32_t pw = 0x80000000u + ((uint32_t)(p[P_E1] - 64) << 24);
    int32_t s1 = v->s[4], s2 = v->s[5], s3 = v->s[6], s4 = v->s[7];
    tsvf_t filter_a, filter_b;
    int32_t cutoff;
    int32_t resonance = cpu202_resonance(p[P_E4]);
    int32_t drive = p[P_E5];
    int32_t submix = p[P_E2] * 258;
    int32_t mainmix = 32767 - submix;
    int32_t keytrack = p[P_E7];
    /* The host ADSR is the first-pass filter envelope source; a dedicated
       filter ADSR is a later milestone, not yet exposed by this prototype. */
    cutoff = (p[P_E3] << 8) + m->cutoff +
             ((p[P_E6] * m->envq15) >> 7) +
             (int32_t)(((int64_t)keytrack * (v->pitch16 - 60 * 16) * 16) / 127);
    cpu202_filter_coeff(&filter_a, &filter_b, cutoff);

    for (i = 0; i < n; i++) {
        int32_t osc, sub, x, y;
        if (p[P_E0] == 1)
            osc = osc_pulse(ph, inc, pw);
        else
            osc = osc_saw(ph, inc);
        sub = osc_pulse(subph, subinc, 0x80000000u);
        ph += inc;
        subph += subinc;
        x = mulq15(osc, mainmix) + mulq15(sub, submix);
        if (drive)
            x = softclip(x + ((x * drive) >> 7));
        y = cpu202_filter_sample(x, &filter_a, &filter_b,
                                 &s1, &s2, &s3, &s4, resonance);
        out[i] += voice_amp(y, m, i) * 2;
    }
    v->ph[0] = ph;
    v->ph[1] = subph;
    v->s[4] = s1;
    v->s[5] = s2;
    v->s[6] = s3;
    v->s[7] = s4;
}

static const preset_t CPU202_PRESETS[] = {
    {"INIT", {0, 64, 0, 90, 24, 0, 0, 64}, {4, 64, 100, 24}, 0, 1, FX(0, 0, 0, 0), PAT(1)},
    {"ACID", {0, 64, 0, 74, 92, 12, 0, 64}, {0, 52, 0, 20}, 42, 1, FX(0, 0, 0, 0), PAT(1)},
    {"BASS", {1, 64, 36, 68, 30, 8, 0, 64}, {0, 70, 0, 18}, 18, 1, FX(0, 0, 0, 0), PAT(2)},
};

static const engine_t ENG_CPU202 = {
    .name = "CPU202",
    .page_title = {"OSC", "FILTER"},
    .edit = {
        {"WAVE", F_ENUM, 0, 1, 0, N_CPU202_WAVE, 0},
        {"PW", F_PCT, 0, 127, 64, 0, 0},
        {"SUB", F_PCT, 0, 127, 0, 0, 0},
        {"CUT", F_CUTOFF, 0, 127, 90, 0, 0},
        {"RES", F_PCT, 0, 127, 24, 0, 0},
        {"DRIVE", F_PCT, 0, 127, 0, 0, 0},
        {"FENV", F_BIPCT, -64, 63, 0, 0, 0},
        {"KTRK", F_PCT, 0, 127, 64, 0, 0},
    },
    .presets = CPU202_PRESETS,
    .npresets = NELEM(CPU202_PRESETS),
    .knob = {P_E3, P_E4, P_ATK, P_REL},
    .poly = 1,
    .keep = 0xF0,
    .note_on = cpu202_note_on,
    .render = cpu202_render,
};


#include <limits.h>
#include <math.h>

typedef struct {
    uint64_t hash;
    uint64_t energy;
    int32_t peak;
    int32_t max_state;
    uint64_t clamp_hits;
} cpu202_result_t;

/* Experimental resonance mappings are tested without altering production DSP. */
static int failures;

static void check(int ok, const char *name)
{
    printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failures++;
}

static int32_t abs32(int32_t x)
{
    return x < 0 ? (x == INT32_MIN ? INT32_MAX : -x) : x;
}

static cpu202_result_t render_cpu202(int wave, int pw, int sub,
                                     int cutoff, int resonance, int drive,
                                     int fenv, int keytrack, int note,
                                     uint32_t blocks)
{
    track_t *t = &trk[0];
    voice_t *v = &t->v[0];
    vmod_t m;
    int32_t out[CTL];
    cpu202_result_t r = {14695981039346656037ull, 0, 0, 0, 0};
    uint32_t b, i, k;

    memset(t, 0, sizeof *t);
    memset(&m, 0, sizeof m);
    cpu202_filter_clamp_hits = 0;

    t->p[P_E0] = (int16_t)wave;
    t->p[P_E1] = (int16_t)pw;
    t->p[P_E2] = (int16_t)sub;
    t->p[P_E3] = (int16_t)cutoff;
    t->p[P_E4] = (int16_t)resonance;
    t->p[P_E5] = (int16_t)drive;
    t->p[P_E6] = (int16_t)fenv;
    t->p[P_E7] = (int16_t)keytrack;

    v->active = 1;
    v->stage = 2;
    v->gate = 1;
    v->pitch16 = note * 16;
    v->env = 1 << 24;
    v->env_out = 32767;
    ENG_CPU202.note_on(t, v);

    m.pitch16 = v->pitch16;
    m.inc = pitch_inc((uint32_t)clamp(v->pitch16, 0, 2047));
    m.amp0 = m.amp1 = 32767;
    m.envq15 = 32767;

    for (b = 0; b < blocks; b++) {
        memset(out, 0, sizeof out);
        ENG_CPU202.render(t, v, out, CTL, &m);

        /* Ignore the initial filter settling period for signal comparisons. */
        if (b >= blocks / 2u) {
            for (i = 0; i < CTL; i++) {
                uint32_t x = (uint32_t)out[i];
                int32_t a = abs32(out[i]);
                for (k = 0; k < 4u; k++) {
                    r.hash ^= (x >> (8u * k)) & 0xffu;
                    r.hash *= 1099511628211ull;
                }
                r.energy += (uint64_t)(uint32_t)a * (uint32_t)a;
                if (a > r.peak)
                    r.peak = a;
            }
        }

        for (k = 4; k < 8u; k++) {
            int32_t a = abs32(v->s[k]);
            if (a > r.max_state)
                r.max_state = a;
        }
    }
    r.clamp_hits = cpu202_filter_clamp_hits;
    return r;
}

static int differs(cpu202_result_t a, cpu202_result_t b)
{
    return a.hash != b.hash;
}

/* Measure the filter alone with a low-level sine so the result is not hidden
 * by oscillator harmonics, envelope movement, or output saturation. */
static double measure_filter_energy(double frequency, int resonance)
{
    tsvf_t a, b;
    int32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0;
    int32_t res = cpu202_resonance(resonance);
    uint32_t phase = 0;
    uint32_t inc = (uint32_t)((frequency * 4294967296.0) / (double)FS);
    uint32_t i;
    uint64_t energy = 0;
    const uint32_t warmup = 4096;
    const uint32_t samples = 32768;

    cpu202_filter_coeff(&a, &b, 70 << 8);
    for (i = 0; i < warmup + samples; i++) {
        int32_t input = (sine_i(phase) * 2048) >> 15;
        int32_t output = cpu202_filter_sample(input, &a, &b,
                                               &s1, &s2, &s3, &s4, res);
        phase += inc;
        if (i >= warmup)
            energy += (uint64_t)((int64_t)output * output);
    }
    return (double)energy / samples;
}

int main(void)
{
    int wave;
    for (wave = 0; wave <= 1; wave++) {
        cpu202_result_t low, high, dry, resonant, clean, driven;
        cpu202_result_t noenv, env, no_sub, with_sub;

        low = render_cpu202(wave, 64, 0, 25, 20, 0, 0, 0, 48, 600);
        high = render_cpu202(wave, 64, 0, 105, 20, 0, 0, 0, 48, 600);
        dry = render_cpu202(wave, 64, 0, 70, 0, 0, 0, 0, 48, 600);
        resonant = render_cpu202(wave, 64, 0, 70, 127, 0, 0, 0, 48, 600);
        clean = render_cpu202(wave, 64, 0, 70, 40, 0, 0, 0, 48, 600);
        driven = render_cpu202(wave, 64, 0, 70, 40, 127, 0, 0, 48, 600);
        noenv = render_cpu202(wave, 64, 0, 70, 40, 0, 0, 0, 48, 600);
        env = render_cpu202(wave, 64, 0, 70, 40, 0, 48, 0, 48, 600);
        no_sub = render_cpu202(wave, 64, 0, 70, 40, 0, 0, 0, 48, 600);
        with_sub = render_cpu202(wave, 64, 100, 70, 40, 0, 0, 0, 48, 600);

        check(differs(low, high), wave ? "PULSE: cutoff changes output" :
                                         "SAW: cutoff changes output");
        check(differs(dry, resonant), wave ? "PULSE: resonance changes output" :
                                            "SAW: resonance changes output");
        check(differs(clean, driven), wave ? "PULSE: drive changes output" :
                                            "SAW: drive changes output");
        check(differs(noenv, env), wave ? "PULSE: filter envelope changes output" :
                                          "SAW: filter envelope changes output");
        check(differs(no_sub, with_sub), wave ? "PULSE: sub oscillator changes output" :
                                                "SAW: sub oscillator changes output");
        check(low.peak > 0 && high.peak > 0,
              wave ? "PULSE: output is non-silent" : "SAW: output is non-silent");
        check(resonant.peak < 2000000 && resonant.max_state < 200000,
              wave ? "PULSE: maximum resonance remains bounded" :
                     "SAW: maximum resonance remains bounded");
    }



    {
        static const int cutoffs[] = {20, 64, 110};
        static const int res_values[] = {64, 72, 76, 80, 84, 88, 92, 96};
        static const int drives[] = {0, 64, 127};
        unsigned ri, di, ci, wi, si;
        uint64_t total_hits[8][3] = {{0}};
        int32_t maximum_state[8][3] = {{0}};
        int32_t maximum_peak[8][3] = {{0}};
        for (wi=0; wi<2; wi++) for (ci=0; ci<3; ci++)
        for (ri=0; ri<8; ri++) for (di=0; di<3; di++) for (si=0; si<2; si++) {
            cpu202_result_t r=render_cpu202((int)wi,64,si?127:0,cutoffs[ci],
                 res_values[ri],drives[di],0,64,ci==0?36:(ci==1?60:84),240);
            total_hits[ri][di]+=r.clamp_hits;
            if(r.max_state>maximum_state[ri][di]) maximum_state[ri][di]=r.max_state;
            if(r.peak>maximum_peak[ri][di]) maximum_peak[ri][di]=r.peak;
        }
        puts("fine resonance threshold sweep (all wave/cutoff/sub combinations):");
        for(ri=0;ri<8;ri++)
            printf("RES %3d: hits %10llu %10llu %10llu | state %6ld %6ld %6ld | peak %6ld %6ld %6ld\\n",
                res_values[ri],(unsigned long long)total_hits[ri][0],
                (unsigned long long)total_hits[ri][1],(unsigned long long)total_hits[ri][2],
                (long)maximum_state[ri][0],(long)maximum_state[ri][1],(long)maximum_state[ri][2],
                (long)maximum_peak[ri][0],(long)maximum_peak[ri][1],(long)maximum_peak[ri][2]);
    }

    {
        static const int cutoffs[] = {20, 64, 110};
        static const int resonances[] = {0, 32, 64, 80, 96, 112, 127};
        static const int drives[] = {0, 64, 127};
        static const int subs[] = {0, 127};
        uint64_t hits[7][3] = {{0}};
        int32_t states[7][3] = {{0}};
        int32_t peaks[7][3] = {{0}};
        uint64_t normal_hits = 0, extreme_hits = 0;
        uint64_t cases = 0;
        int32_t max_state = 0, max_peak = 0;
        unsigned wi, ci, ri, di, si;

        for (wi = 0; wi < 2; wi++) {
            for (ci = 0; ci < sizeof cutoffs / sizeof cutoffs[0]; ci++) {
                for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
                    for (di = 0; di < sizeof drives / sizeof drives[0]; di++) {
                        for (si = 0; si < sizeof subs / sizeof subs[0]; si++) {
                            cpu202_result_t r = render_cpu202(
                                (int)wi, 64, subs[si], cutoffs[ci],
                                resonances[ri], drives[di], 0, 64,
                                (ci == 0 ? 36 : (ci == 1 ? 60 : 84)), 240);
                            cases++;
                            hits[ri][di] += r.clamp_hits;
                            if (r.max_state > states[ri][di])
                                states[ri][di] = r.max_state;
                            if (r.peak > peaks[ri][di])
                                peaks[ri][di] = r.peak;
                            if (resonances[ri] <= 64 && drives[di] <= 64)
                                normal_hits += r.clamp_hits;
                            else
                                extreme_hits += r.clamp_hits;
                            if (r.max_state > max_state)
                                max_state = r.max_state;
                            if (r.peak > max_peak)
                                max_peak = r.peak;
                            if (r.peak >= 2000000 || r.max_state > 150000)
                                failures++;
                        }
                    }
                }
            }
        }
        check(normal_hits == 0,
              "parameter sweep: no filter-state clamp hits at moderate resonance/drive");
        check(max_peak < 2000000 && max_state <= 150000,
              "parameter sweep: output and filter states remain bounded");
        printf("parameter sweep: cases=%llu moderate_clamp_hits=%llu extreme_clamp_hits=%llu max_state=%ld max_output=%ld\\n",
               (unsigned long long)cases,
               (unsigned long long)normal_hits,
               (unsigned long long)extreme_hits,
               (long)max_state, (long)max_peak);
        printf("clamp-hit matrix (rows=RES, columns=DRIVE 0/64/127):\\n");
        for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
            printf("RES %3d: %10llu %10llu %10llu | max states %6ld %6ld %6ld | peaks %6ld %6ld %6ld\\n",
                   resonances[ri],
                   (unsigned long long)hits[ri][0],
                   (unsigned long long)hits[ri][1],
                   (unsigned long long)hits[ri][2],
                   (long)states[ri][0], (long)states[ri][1], (long)states[ri][2],
                   (long)peaks[ri][0], (long)peaks[ri][1], (long)peaks[ri][2]);
        }
    }

    {
        const double fc = 30.0 * pow(16000.0 / 30.0, 70.0 / 127.0);
        double pass = measure_filter_energy(100.0, 0);
        double at_cut = measure_filter_energy(fc, 0);
        double at_2x = measure_filter_energy(fc * 2.0, 0);
        double at_4x = measure_filter_energy(fc * 4.0, 0);
        double resonant = measure_filter_energy(fc, 127);
        check(at_cut / pass > 0.30 && at_cut / pass < 0.80,
              "4-pole response is near -3 dB at programmed cutoff");
        check(at_2x / pass < 0.08,
              "4-pole response attenuates at twice cutoff");
        check(at_4x / pass < 0.01,
              "4-pole response has a steep high-frequency rolloff");
        check(resonant > at_cut * 2.0,
              "resonance produces a measurable peak at cutoff");
        printf("filter energy ratios: fc=%.4f 2fc=%.5f 4fc=%.6f resonance=%.3f x\\n",
               at_cut / pass, at_2x / pass, at_4x / pass, resonant / at_cut);
    }

    {
        cpu202_result_t a = render_cpu202(0, 64, 0, 70, 127, 127,
                                          63, 127, 84, 12000);
        check(a.peak < 2000000 && a.max_state < 200000,
              "long maximum-stress render remains bounded");
        printf("stress peak=%ld max_filter_state=%ld\n",
               (long)a.peak, (long)a.max_state);
    }

    printf("\nCPU202 host tests: %s (%d failures)\n",
           failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
