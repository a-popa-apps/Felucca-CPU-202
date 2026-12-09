/* SPDX-License-Identifier: GPL-3.0-only
 * CPU202 standalone DSP regression tests.
 *
 * Reuses the Felucca-Engines host and generated tables, but does not alter
 * its six-engine golden output or the upstream submodule.
 */
#ifndef CPU202_FILTER_OTA_CASCADE
#define CPU202_FILTER_OTA_CASCADE 0
#endif
#if CPU202_FILTER_OTA_CASCADE
/* OTA coefficients are in the firmware-generated table, alongside the
 * engine tables consumed by the shared host harness. */
#define FE_TABLES_H "../../src/felucca_tables.h"
#endif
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
#define CPU202_EXPERIMENT_MAPPING 4
#endif
#include "../src/eng_cpu202.c"

#include <limits.h>
#include <math.h>
#include "../src/voice_filter_mod.h"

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

static cpu202_result_t render_cpu202_with_host_cutoff(int wave, int pw, int sub,
                                                       int cutoff, int resonance, int drive,
                                                       int fenv, int keytrack, int note,
                                                       int32_t host_cutoff,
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
    m.cutoff = host_cutoff;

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

static cpu202_result_t render_cpu202(int wave, int pw, int sub,
                                     int cutoff, int resonance, int drive,
                                     int fenv, int keytrack, int note,
                                     uint32_t blocks)
{
    return render_cpu202_with_host_cutoff(wave, pw, sub, cutoff, resonance,
                                          drive, fenv, keytrack, note, 0, blocks);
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
    int32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0, feedback_state = 0;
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
                                               &s1, &s2, &s3, &s4,
                                               &feedback_state, res);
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



    /* Exercise the exact fixed-routing helper used by voice.c, then feed
     * its host cutoff offset into the CPU-202 render path. P_ED_FLT and
     * P_LD_FLT are host-level routings, distinct from CPU-202 FENV/KTRK. */
    {
        const int32_t env_mod = voice_filter_cutoff_mod(0, 0, 32767, 63, 0);
        const int32_t lfo_up = voice_filter_cutoff_mod(32767, 63, 0, 0, 0);
        const int32_t lfo_down = voice_filter_cutoff_mod(-32768, 63, 0, 0, 0);
        const int32_t accent = voice_filter_cutoff_mod(0, 0, 32767, 0, 1);
        const int32_t env_accent = voice_filter_cutoff_mod(0, 0, 32767, 63, 1);
        cpu202_result_t base, env, lfo_positive, lfo_negative, accented, env_accented;

        check(env_mod == 16127, "host P_ED_FLT uses the expected Q15-to-cutoff scaling");
        check(lfo_up == 16127 && lfo_down == -16128,
              "host P_LD_FLT supports positive and negative cutoff modulation");
        check(accent == 6143 && env_accent == 22270,
              "velocity accent adds its fixed envelope cutoff offset");

        base = render_cpu202_with_host_cutoff(0, 64, 0, 50, 84, 127,
                                               0, 0, 84, 0, 12000);
        env = render_cpu202_with_host_cutoff(0, 64, 0, 50, 84, 127,
                                              0, 0, 84, env_mod, 12000);
        lfo_positive = render_cpu202_with_host_cutoff(0, 64, 0, 50, 84, 127,
                                                       0, 0, 84, lfo_up, 12000);
        lfo_negative = render_cpu202_with_host_cutoff(0, 64, 0, 50, 84, 127,
                                                       0, 0, 84, lfo_down, 12000);
        accented = render_cpu202_with_host_cutoff(0, 64, 0, 50, 84, 127,
                                                   0, 0, 84, accent, 12000);
        env_accented = render_cpu202_with_host_cutoff(0, 64, 0, 50, 84, 127,
                                                       0, 0, 84, env_accent, 12000);

        printf("host cutoff modulation (base cutoff=50, RES=84, DRIVE=127):\n");
        printf("  base          offset=%6ld hash=%016llx state=%ld clamp_hits=%llu\n",
               (long)0, (unsigned long long)base.hash, (long)base.max_state,
               (unsigned long long)base.clamp_hits);
        printf("  P_ED_FLT      offset=%6ld hash=%016llx state=%ld clamp_hits=%llu\n",
               (long)env_mod, (unsigned long long)env.hash, (long)env.max_state,
               (unsigned long long)env.clamp_hits);
        printf("  P_LD_FLT +    offset=%6ld hash=%016llx state=%ld clamp_hits=%llu\n",
               (long)lfo_up, (unsigned long long)lfo_positive.hash,
               (long)lfo_positive.max_state, (unsigned long long)lfo_positive.clamp_hits);
        printf("  P_LD_FLT -    offset=%6ld hash=%016llx state=%ld clamp_hits=%llu\n",
               (long)lfo_down, (unsigned long long)lfo_negative.hash,
               (long)lfo_negative.max_state, (unsigned long long)lfo_negative.clamp_hits);
        printf("  accent        offset=%6ld hash=%016llx state=%ld clamp_hits=%llu\n",
               (long)accent, (unsigned long long)accented.hash,
               (long)accented.max_state, (unsigned long long)accented.clamp_hits);
        printf("  env + accent  offset=%6ld hash=%016llx state=%ld clamp_hits=%llu\n",
               (long)env_accent, (unsigned long long)env_accented.hash,
               (long)env_accented.max_state, (unsigned long long)env_accented.clamp_hits);

        check(differs(base, env), "host P_ED_FLT changes CPU-202 rendered output");
        check(differs(base, lfo_positive), "host positive P_LD_FLT changes CPU-202 output");
        check(differs(base, lfo_negative), "host negative P_LD_FLT changes CPU-202 output");
        check(differs(base, accented), "host velocity accent changes CPU-202 output");
        check(differs(env, env_accented), "velocity accent adds to host envelope cutoff modulation");
        check(base.max_state < 150000 && base.clamp_hits == 0 &&
              env.max_state < 150000 && env.clamp_hits == 0 &&
              lfo_positive.max_state < 150000 && lfo_positive.clamp_hits == 0 &&
              lfo_negative.max_state < 150000 && lfo_negative.clamp_hits == 0 &&
              accented.max_state < 150000 && accented.clamp_hits == 0 &&
              env_accented.max_state < 150000 && env_accented.clamp_hits == 0,
              "host cutoff modulation renders remain unclamped at RES 84");
    }

    /* Isolate FENV and KTRK at a base cutoff that avoids premature saturation.
     * At note 84, cutoff 50 yields effective cutoffs 50, ~113, 74 and 127. */
    {
        cpu202_result_t base, fenv_only, keytrack_only, both;
        base = render_cpu202(0, 64, 0, 50, 84, 127, 0, 0, 84, 12000);
        fenv_only = render_cpu202(0, 64, 0, 50, 84, 127, 63, 0, 84, 12000);
        keytrack_only = render_cpu202(0, 64, 0, 50, 84, 127, 0, 127, 84, 12000);
        both = render_cpu202(0, 64, 0, 50, 84, 127, 63, 127, 84, 12000);

        printf("FENV/KTRK isolation (cutoff=50, RES=84, DRIVE=127, note=84):\n");
        printf("  none       hash=%016llx peak=%ld state=%ld clamp_hits=%llu\n",
               (unsigned long long)base.hash, (long)base.peak,
               (long)base.max_state, (unsigned long long)base.clamp_hits);
        printf("  FENV only  hash=%016llx peak=%ld state=%ld clamp_hits=%llu\n",
               (unsigned long long)fenv_only.hash, (long)fenv_only.peak,
               (long)fenv_only.max_state, (unsigned long long)fenv_only.clamp_hits);
        printf("  KTRK only  hash=%016llx peak=%ld state=%ld clamp_hits=%llu\n",
               (unsigned long long)keytrack_only.hash, (long)keytrack_only.peak,
               (long)keytrack_only.max_state, (unsigned long long)keytrack_only.clamp_hits);
        printf("  both       hash=%016llx peak=%ld state=%ld clamp_hits=%llu\n",
               (unsigned long long)both.hash, (long)both.peak,
               (long)both.max_state, (unsigned long long)both.clamp_hits);

        check(differs(base, fenv_only), "FENV independently changes cutoff/output");
        check(differs(base, keytrack_only), "KTRK independently changes cutoff/output");
        check(differs(fenv_only, both), "KTRK adds a distinct effect with FENV enabled");
        check(differs(keytrack_only, both), "FENV adds a distinct effect with KTRK enabled");
        check(base.max_state < 150000 && base.clamp_hits == 0,
              "no modulation: filter states remain unclamped");
        check(fenv_only.max_state < 150000 && fenv_only.clamp_hits == 0,
              "FENV only: filter states remain unclamped");
        check(keytrack_only.max_state < 150000 && keytrack_only.clamp_hits == 0,
              "KTRK only: filter states remain unclamped");
        check(both.max_state < 150000 && both.clamp_hits == 0,
              "FENV + KTRK: filter states remain unclamped");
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
            printf("RES %3d: hits %10llu %10llu %10llu | state %6ld %6ld %6ld | peak %6ld %6ld %6ld\n",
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
        printf("parameter sweep: cases=%llu moderate_clamp_hits=%llu extreme_clamp_hits=%llu max_state=%ld max_output=%ld\n",
               (unsigned long long)cases,
               (unsigned long long)normal_hits,
               (unsigned long long)extreme_hits,
               (long)max_state, (long)max_peak);
        printf("clamp-hit matrix (rows=RES, columns=DRIVE 0/64/127):\n");
        for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
            printf("RES %3d: %10llu %10llu %10llu | max states %6ld %6ld %6ld | peaks %6ld %6ld %6ld\n",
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
        check(at_2x / pass < 0.12,
              "4-pole response attenuates at twice cutoff");
        check(at_4x / pass < 0.01,
              "4-pole response has a steep high-frequency rolloff");
        check(resonant > at_cut * 2.0,
              "resonance produces a measurable peak at cutoff");
        printf("filter energy ratios: fc=%.4f 2fc=%.5f 4fc=%.6f resonance=%.3f x\n",
               at_cut / pass, at_2x / pass, at_4x / pass, resonant / at_cut);
    }

    /* At the first failing resonance point, separate FENV and KTRK effects.
     * Keep waveform, cutoff, drive, note and render length identical. */
    {
        static const int mods[][2] = {
            {0, 64},   /* A: baseline FENV, nominal key tracking */
            {63, 64},  /* B: FENV only */
            {0, 127},  /* C: maximum key tracking only */
            {63, 127}  /* D: both modulation sources */
        };
        unsigned mi;
        puts("RES 88 modulation isolation (cutoff 70, DRIVE 127, note 84):");
        for (mi = 0; mi < sizeof mods / sizeof mods[0]; mi++) {
            cpu202_result_t r = render_cpu202(0, 64, 0, 70, 88, 127,
                mods[mi][0], mods[mi][1], 84, 12000);
            printf("%c: FENV %2d KTRK %3d clamp_hits=%llu max_state=%ld peak=%ld hash=%016llx\\n",
                'A' + (int)mi, mods[mi][0], mods[mi][1],
                (unsigned long long)r.clamp_hits, (long)r.max_state,
                (long)r.peak, (unsigned long long)r.hash);
        }
    }

    {
        static const int stress_resonances[] = {64, 72, 76, 80, 84, 88, 92, 96};
        static const int stress_drives[] = {0, 64, 127};
        static const int stress_mods[][2] = {{0, 64}, {63, 127}};
        unsigned ri, di, mi;
        int stress_failures = 0;
        puts("long-render stress matrix (note 84; modulation: FENV/KTRK 0/64 or 63/127):");
        for (mi = 0; mi < sizeof stress_mods / sizeof stress_mods[0]; mi++) {
            for (ri = 0; ri < sizeof stress_resonances / sizeof stress_resonances[0]; ri++) {
                for (di = 0; di < sizeof stress_drives / sizeof stress_drives[0]; di++) {
                    cpu202_result_t r = render_cpu202(0, 64, 0, 70,
                        stress_resonances[ri], stress_drives[di],
                        stress_mods[mi][0], stress_mods[mi][1], 84, 12000);
                    printf("FENV %2d KTRK %3d RES %3d DRIVE %3d: clamp_hits=%llu max_state=%ld peak=%ld\n",
                        stress_mods[mi][0], stress_mods[mi][1],
                        stress_resonances[ri], stress_drives[di],
                        (unsigned long long)r.clamp_hits,
                        (long)r.max_state, (long)r.peak);
                    if (r.peak >= 2000000 || r.max_state >= 150000 || r.clamp_hits != 0)
                        stress_failures++;
                }
            }
        }
        check(stress_failures == 0,
              "long-render stress matrix has no filter-state clamp hits");
    }

    printf("\nCPU202 host tests: %s (%d failures)\n",
           failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
