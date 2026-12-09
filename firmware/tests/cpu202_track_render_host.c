/* SPDX-License-Identifier: GPL-3.0-only
 * CPU-202 integration regression: exercise the production track_render path.
 *
 * This host compiles the real core.h, mod.c, voice.c and CPU-202 engine in one
 * translation unit, with minimal metadata stubs for unrelated engine/UI code.
 * The engine table contains only CPU-202 and DRUM for track_render dispatch.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#ifndef FELUCCA_CPU2
#define FELUCCA_CPU2 1
#endif
#define FELUCCA_SLICE 0
#include "../src/felucca_tables.h"
#include "../src/core.h"
#include "../engines/src/dsp.c"

#ifndef CPU202_EXPERIMENT_MAPPING
#define CPU202_EXPERIMENT_MAPPING 4
#endif

static uint64_t filter_clamp_hits;
static void test_filter_state_hit(int32_t state)
{
    if (state == 150000 || state == -150000)
        filter_clamp_hits++;
}
#define CPU202_FILTER_STATE_HIT(state) test_filter_state_hit(state)
#include "../src/eng_cpu202.c"

static const engine_t ENG_DRUM = {0};
static const engine_t *const ENGINES[NENGINES] = {
    [ENGI_DRUM] = &ENG_DRUM,
    [ENGI_CPU202] = &ENG_CPU202
};
static inline uint32_t eng_idx(uint32_t e) { return e < NENGINES ? e : 0u; }
#define ENGI_FM6 12u

/* Minimal host symbols used by the real voice/modulation code. The tested
 * path only selects CPU-202, but voice.c keeps the common engine dispatch. */
static const param_desc_t TP[P_COUNT];
static const char *const N_MSRC[11];
static const char *const N_MDST[23];
static const uint8_t LSYNC_DIV[11] = {0, 9, 8, 7, 6, 0, 1, 4, 2, 5, 3};
static const uint16_t ESYNC_UNITS[25] = {
    0, 4, 6, 8, 9, 12, 16, 18, 24, 32, 36, 48, 64,
    72, 96, 128, 144, 192, 256, 288, 384, 576, 768, 1152, 1536
};
static uint32_t esync_idx(int32_t v) { return (uint32_t)(v & 127) * 25u >> 7; }
static const param_desc_t *track_desc(const track_t *t, uint32_t id)
{
    (void)t;
    return &TP[id < P_COUNT ? id : 0];
}
static uint32_t rng(void)
{
    static uint32_t state = 0x13579BDFu;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
static voice_t *drum_reuse(track_t *t, uint32_t note)
{
    (void)t; (void)note;
    return 0;
}
static void eng_mem_claim(const track_t *t) { (void)t; }
static void fm6_eff_drop(track_t *t) { (void)t; }

#include "../src/mod.c"
#include "../src/voice.c"

/* track_render's LFO SYNC / ENV SYNC dependencies; these tests keep SYNC off. */
static uint32_t beat_samples(void) { return FS * 60u / 120u; }
static uint32_t div_samples(uint32_t div) { return div ? beat_samples() / div : beat_samples(); }

typedef struct {
    uint64_t hash;
    int32_t peak;
    int32_t env_min, env_max;
    int32_t lfo_min, lfo_max;
    int32_t state_max;
    uint64_t clamp_hits;
} render_result_t;

static int failures;

static void check(int ok, const char *name)
{
    printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failures++;
}

static render_result_t render_track(int fixed_depth, int matrix_lfo, int matrix_env,
                                    int matrix_depth, int fenv, int keytrack,
                                    int resonance, int drive, uint32_t blocks)
{
    track_t *t = &trk[0];
    voice_t *v = &t->v[0];
    int32_t out[CTL];
    render_result_t r = {14695981039346656037ull, 0, INT32_MAX, INT32_MIN,
                         INT32_MAX, INT32_MIN, 0, 0};
    uint32_t b, i, k;

    memset(t, 0, sizeof *t);
    memset(&song, 0, sizeof song);
    MOD_W_CLEAR();
    filter_clamp_hits = 0;

    t->engine = ENGI_CPU202;
    t->eng_req = ENGI_CPU202;
    t->p[P_ATK] = 38;
    t->p[P_DEC] = 54;
    t->p[P_SUS] = 76;
    t->p[P_REL] = 48;
    t->p[P_LRATE] = 88;
    t->p[P_LWAVE] = 1;          /* triangle: deterministic bipolar sweep */
    t->p[P_LSYNC] = 0;
    t->p[P_LFADE] = 0;
    t->p[P_LPOL] = 0;
    t->p[P_LD_FLT] = fixed_depth * 40 / 127;
    t->p[P_ED_FLT] = fixed_depth * 48 / 127;

    t->p[P_E0] = 0;             /* SAW */
    t->p[P_E1] = 64;
    t->p[P_E2] = 0;
    t->p[P_E3] = 50;
    t->p[P_E4] = resonance;
    t->p[P_E5] = drive;
    t->p[P_E6] = fenv;           /* CPU-202's own envelope-to-cutoff route */
    t->p[P_E7] = keytrack;      /* CPU-202's own keyboard tracking */

    if (matrix_lfo) {
        t->p[P_M1SRC] = MS_LFO;
        t->p[P_M1DST] = MD_CUT;
        t->p[P_M1AMT] = matrix_depth * 32 / 127;
    }
    if (matrix_env) {
        t->p[P_M2SRC] = MS_ENV;
        t->p[P_M2DST] = MD_CUT;
        t->p[P_M2AMT] = matrix_depth * 32 / 127;
    }

    v->active = 1;
    v->stage = 1;
    v->gate = 1;
    v->vel = 120;               /* includes the production velocity-accent path */
    v->note = 84;
    v->pitch16 = v->pitch_cur = 84 * 16;
    v->env = 0;
    v->env_out = 0;
    v->age = 1;
    t->m_vi = 0;
    t->m_vel = v->vel;
    t->m_key = v->note;
    t->lfo_fade = 32767;
    ENG_CPU202.note_on(t, v);

    for (b = 0; b < blocks; b++) {
        memset(out, 0, sizeof out);
        /* Same ordering as fx.c mix_part(): matrix setup, track_render, restore. */
        mod_begin(t);
        track_render(t, out, CTL);
        mod_end(t);
#if FELUCCA_CPU2
        /* fx.c mix_block completes the split LFO update after all parts render. */
        track_lfo_end(t);
#endif

        if (v->env < r.env_min) r.env_min = v->env;
        if (v->env > r.env_max) r.env_max = v->env;
        if (t->lfo_val < r.lfo_min) r.lfo_min = t->lfo_val;
        if (t->lfo_val > r.lfo_max) r.lfo_max = t->lfo_val;

        for (i = 0; i < CTL; i++) {
            uint32_t x = (uint32_t)out[i];
            int32_t a = x & 0x80000000u ? (int32_t)(~x + 1u) : (int32_t)x;
            for (k = 0; k < 4u; k++) {
                r.hash ^= (x >> (8u * k)) & 0xffu;
                r.hash *= 1099511628211ull;
            }
            if (a > r.peak) r.peak = a;
        }
        for (k = 4; k < 8u; k++) {
            int32_t a = v->s[k] < 0 ? -v->s[k] : v->s[k];
            if (a > r.state_max) r.state_max = a;
        }
    }
    r.clamp_hits = filter_clamp_hits;
    return r;
}

static int different(render_result_t a, render_result_t b)
{
    return a.hash != b.hash;
}


/*
 * Drive real note-on/off events through voice.c while the CPU-202 engine is
 * rendering. This specifically exercises voice_start()'s retrigger policy:
 * the amp envelope restarts from its current level and CPU-202 phase/filter
 * memory (engine keep mask 0xF0) must survive a retrigger.
 */

static voice_t *find_active_note(track_t *t, uint32_t note)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].note == note)
            return &t->v[i];
    return 0;
}

static render_result_t render_note_transitions(int fenv, int keytrack,
                                               int resonance, int drive,
                                               int fixed_depth, int matrix_routes,
                                               int *events_ok)
{
    track_t *t = &trk[0];
    int32_t out[CTL];
    render_result_t r = {14695981039346656037ull, 0, INT32_MAX, INT32_MIN,
                         INT32_MAX, INT32_MIN, 0, 0};
    uint32_t b, i, k;
    int32_t release_env_at_off = 0, reattack_env = 0;
    voice_t *v;

    memset(t, 0, sizeof *t);
    memset(&song, 0, sizeof song);
    MOD_W_CLEAR();
    filter_clamp_hits = 0;

    t->engine = ENGI_CPU202;
    t->eng_req = ENGI_CPU202;
    t->p[P_VOICE] = V_POLY;
    t->p[P_ATK] = 38;
    t->p[P_DEC] = 54;
    t->p[P_SUS] = 76;
    t->p[P_REL] = 48;
    t->p[P_LRATE] = 88;
    t->p[P_LWAVE] = 1;
    t->p[P_LSYNC] = 0;
    t->p[P_LFADE] = 0;
    t->p[P_LPOL] = 0;
    t->p[P_LD_FLT] = fixed_depth * 40 / 127;
    t->p[P_ED_FLT] = fixed_depth * 48 / 127;
    t->p[P_E0] = 0;
    t->p[P_E1] = 64;
    t->p[P_E2] = 0;
    t->p[P_E3] = 50;
    t->p[P_E4] = resonance;
    t->p[P_E5] = drive;
    t->p[P_E6] = fenv;
    t->p[P_E7] = keytrack;
    if (matrix_routes) {
        t->p[P_M1SRC] = MS_LFO;
        t->p[P_M1DST] = MD_CUT;
        t->p[P_M1AMT] = 32;
        t->p[P_M2SRC] = MS_ENV;
        t->p[P_M2DST] = MD_CUT;
        t->p[P_M2AMT] = 32;
    }
    t->lfo_fade = 32767;
    *events_ok = 1;

    for (b = 0; b < 900u; b++) {
        if (b == 257u) {
            v = find_active_note(t, 84);
            if (!v || v->env <= reattack_env)
                *events_ok = 0; /* reattack must rise from the preserved release level */
        }

        if (b == 0u) {
            trk_note_on(t, 72, 120);
            v = find_active_note(t, 72);
            if (!v || !v->gate)
                *events_ok = 0;
        } else if (b == 96u) {
            /* Same-pitch retrigger: preserve current envelope, phases and filter state. */
            v = find_active_note(t, 72);
            if (!v) {
                *events_ok = 0;
            } else {
                uint32_t ph0 = v->ph[0], ph1 = v->ph[1];
                int32_t env = v->env;
                int32_t s4 = v->s[4], s5 = v->s[5], s6 = v->s[6], s7 = v->s[7];
                trk_note_on(t, 72, 108);
                if (!v->active || !v->gate || v->stage != 1u ||
                    v->env != env || v->ph[0] != ph0 || v->ph[1] != ph1 ||
                    v->s[4] != s4 || v->s[5] != s5 ||
                    v->s[6] != s6 || v->s[7] != s7)
                    *events_ok = 0;
            }
        } else if (b == 160u) {
            /* CPU-202 is a one-voice engine: a pitch jump reuses its sole voice. */
            trk_note_on(t, 84, 116);
            v = find_active_note(t, 84);
            if (!v || !v->gate || v->note != 84 || find_active_note(t, 72))
                *events_ok = 0;
        } else if (b == 192u) {
            /* A stale note-off for the previous pitch must not kill the new pitch. */
            trk_note_off(t, 72);
            v = find_active_note(t, 84);
            if (!v || !v->gate)
                *events_ok = 0;
        } else if (b == 224u) {
            /* Release current pitch; the voice should remain active in its release tail. */
            v = find_active_note(t, 84);
            trk_note_off(t, 84);
            if (!v) {
                *events_ok = 0;
            } else {
                release_env_at_off = v->env;
                if (v->gate || v->stage != 3u)
                    *events_ok = 0;
            }
        } else if (b == 256u) {
            /* Reattack during release and preserve oscillator/filter memory. */
            v = find_active_note(t, 84);
            if (!v) {
                *events_ok = 0;
            } else {
                int32_t env = v->env;
                int32_t s4 = v->s[4], s5 = v->s[5], s6 = v->s[6], s7 = v->s[7];
                uint32_t ph0 = v->ph[0], ph1 = v->ph[1];
                if (!v->active || v->stage != 3u || env <= 0 ||
                    env >= release_env_at_off)
                    *events_ok = 0;
                trk_note_on(t, 84, 120);
                reattack_env = v->env;
                if (!v->active || !v->gate || v->stage != 1u ||
                    v->env != env || v->s[4] != s4 || v->s[5] != s5 ||
                    v->s[6] != s6 || v->s[7] != s7 ||
                    v->ph[0] != ph0 || v->ph[1] != ph1)
                    *events_ok = 0;
            }
        } else if (b == 320u) {
            trk_note_off(t, 84);
            v = find_active_note(t, 84);
            if (!v || v->gate || v->stage != 3u)
                *events_ok = 0;
        } else if (b == 500u) {
            trk_note_on(t, 60, 100);
            v = find_active_note(t, 60);
            if (!v || !v->gate)
                *events_ok = 0;
        } else if (b == 510u) {
            v = find_active_note(t, 60);
            trk_note_off(t, 60); /* deliberately short gate */
            if (!v || v->gate || v->stage != 3u)
                *events_ok = 0;
        } else if (b == 520u) {
            trk_note_on(t, 96, 127); /* wide upward pitch jump */
            v = find_active_note(t, 96);
            if (!v || !v->gate || v->pitch16 != 96 * 16)
                *events_ok = 0;
        } else if (b == 530u) {
            v = find_active_note(t, 96);
            trk_note_off(t, 96);
            if (!v || v->gate || v->stage != 3u)
                *events_ok = 0;
        }

        memset(out, 0, sizeof out);
        mod_begin(t);
        track_render(t, out, CTL);
        mod_end(t);
#if FELUCCA_CPU2
        track_lfo_end(t);
#endif

        for (i = 0; i < CTL; i++) {
            uint32_t x = (uint32_t)out[i];
            int32_t a = x & 0x80000000u ? (int32_t)(~x + 1u) : (int32_t)x;
            for (k = 0; k < 4u; k++) {
                r.hash ^= (x >> (8u * k)) & 0xffu;
                r.hash *= 1099511628211ull;
            }
            if (a > r.peak) r.peak = a;
        }
        for (i = 0; i < NVOICE; i++) {
            v = &t->v[i];
            if (v->active) {
                if (v->env < r.env_min) r.env_min = v->env;
                if (v->env > r.env_max) r.env_max = v->env;
                for (k = 4; k < 8u; k++) {
                    int32_t a = v->s[k] < 0 ? -v->s[k] : v->s[k];
                    if (a > r.state_max) r.state_max = a;
                }
            }
        }
    }
    r.clamp_hits = filter_clamp_hits;
    return r;
}



static void long_phrase_event_fail(uint32_t block, uint32_t phase, int *ok)
{
    if (*ok)
        printf("  LONG PHRASE EVENT FAIL block=%u phase=%u\\n", block, phase);
    *ok = 0;
}

/*
 * Long-form single-voice phrase stress. CPU-202 exposes one voice, so
 * "overlapping release tails" here means repeatedly reattacking that voice
 * before its prior release has ended, while oscillator/filter memory carries
 * across the retrigger. The phrase repeats for 8 cycles (6144 control blocks).
 */
static render_result_t render_long_phrase(int fenv, int keytrack,
                                          int resonance, int drive,
                                          int *events_ok)
{
    track_t *t = &trk[0];
    int32_t out[CTL];
    render_result_t r = {14695981039346656037ull, 0, INT32_MAX, INT32_MIN,
                         INT32_MAX, INT32_MIN, 0, 0};
    uint32_t b, i, k;
    int32_t reattack_env = -1;
    uint32_t reattack_at = UINT32_MAX;
    voice_t *v;

    memset(t, 0, sizeof *t);
    memset(&song, 0, sizeof song);
    MOD_W_CLEAR();
    filter_clamp_hits = 0;

    t->engine = ENGI_CPU202;
    t->eng_req = ENGI_CPU202;
    t->p[P_VOICE] = V_POLY;
    t->p[P_ATK] = 38;
    t->p[P_DEC] = 54;
    t->p[P_SUS] = 76;
    t->p[P_REL] = 96; /* deliberately long tail for the later reattack */
    t->p[P_LRATE] = 103;
    t->p[P_LWAVE] = 1;
    t->p[P_LSYNC] = 0;
    t->p[P_LFADE] = 0;
    t->p[P_LPOL] = 0;
    t->p[P_LD_FLT] = 40;
    t->p[P_ED_FLT] = 48;
    t->p[P_LD_PIT] = 18;
    t->p[P_ED_PIT] = 12;
    t->p[P_E0] = 0;
    t->p[P_E1] = 64;
    t->p[P_E2] = 0;
    t->p[P_E3] = 50;
    t->p[P_E4] = resonance;
    t->p[P_E5] = drive;
    t->p[P_E6] = fenv;
    t->p[P_E7] = keytrack;
    t->p[P_M1SRC] = MS_LFO;
    t->p[P_M1DST] = MD_CUT;
    t->p[P_M1AMT] = 32;
    t->p[P_M2SRC] = MS_ENV;
    t->p[P_M2DST] = MD_CUT;
    t->p[P_M2AMT] = 32;
    t->lfo_fade = 32767;
    *events_ok = 1;

    for (b = 0; b < 6144u; b++) {
        uint32_t cycle = b / 768u;
        uint32_t phase = b % 768u;
        uint32_t a = 48u + (cycle % 4u) * 2u;
        uint32_t n_b = a + 12u, n_c = a - 12u, n_d = a + 24u;
        uint32_t n_e = a + 7u, n_f = a + 19u, n_g = a - 7u;

        if (b == reattack_at) {
            v = find_active_note(t, t->v[0].note);
            if (!v || !v->gate || v->stage != 1u || v->env <= reattack_env)
                long_phrase_event_fail(b, phase, events_ok);
            reattack_at = UINT32_MAX;
        }

        if (phase == 0u) {
            /* New phrase begins while the previous phrase may still be releasing. */
            trk_note_on(t, a, 118);
            v = find_active_note(t, a);
            if (!v || !v->gate)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 64u) {
            /* Held same-note retrigger: attack restarts from current level. */
            v = find_active_note(t, a);
            if (!v) {
                long_phrase_event_fail(b, phase, events_ok);
            } else {
                uint32_t ph0 = v->ph[0], ph1 = v->ph[1];
                int32_t env = v->env, s4 = v->s[4], s5 = v->s[5];
                int32_t s6 = v->s[6], s7 = v->s[7];
                trk_note_on(t, a, 105);
                if (!v->gate || v->stage != 1u || v->env != env ||
                    v->ph[0] != ph0 || v->ph[1] != ph1 ||
                    v->s[4] != s4 || v->s[5] != s5 ||
                    v->s[6] != s6 || v->s[7] != s7)
                    long_phrase_event_fail(b, phase, events_ok);
            }
        } else if (phase == 128u) {
            trk_note_on(t, n_b, 116); /* rapid pitch change while gate remains high */
            v = find_active_note(t, n_b);
            if (!v || !v->gate || v->pitch16 != (int32_t)n_b * 16)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 144u) {
            trk_note_off(t, a);       /* stale note-off must not release the new pitch */
            v = find_active_note(t, n_b);
            if (!v || !v->gate)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 192u) {
            v = find_active_note(t, n_b);
            trk_note_off(t, n_b);
            if (!v || v->gate || v->stage != 3u)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 200u) {
            /* Reattack only 8 blocks into release; require genuine release-tail overlap. */
            v = find_active_note(t, n_b);
            if (!v || v->stage != 3u || v->env <= 0) {
                long_phrase_event_fail(b, phase, events_ok);
            } else {
                int32_t env = v->env, s4 = v->s[4], s5 = v->s[5];
                int32_t s6 = v->s[6], s7 = v->s[7];
                uint32_t ph0 = v->ph[0], ph1 = v->ph[1];
                trk_note_on(t, n_c, 120);
                v = find_active_note(t, n_c);
                if (!v || !v->gate || v->stage != 1u || v->env != env ||
                    v->ph[0] != ph0 || v->ph[1] != ph1 ||
                    v->s[4] != s4 || v->s[5] != s5 ||
                    v->s[6] != s6 || v->s[7] != s7) {
                    long_phrase_event_fail(b, phase, events_ok);
                } else {
                    reattack_env = env;
                    reattack_at = b + 1u;
                }
            }
        } else if (phase == 208u) {
            trk_note_on(t, n_d, 124); /* rapid second pitch change, 8 blocks later */
            v = find_active_note(t, n_d);
            if (!v || !v->gate)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 216u) {
            trk_note_off(t, n_c);      /* stale off after another pitch jump */
            v = find_active_note(t, n_d);
            if (!v || !v->gate)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 224u) {
            trk_note_off(t, n_d);
            v = find_active_note(t, n_d);
            if (!v || v->gate || v->stage != 3u)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 232u) {
            v = find_active_note(t, n_d);
            if (!v || v->stage != 3u || v->env <= 0) {
                long_phrase_event_fail(b, phase, events_ok);
            } else {
                int32_t env = v->env, s4 = v->s[4], s5 = v->s[5];
                int32_t s6 = v->s[6], s7 = v->s[7];
                uint32_t ph0 = v->ph[0], ph1 = v->ph[1];
                trk_note_on(t, n_e, 120);
                v = find_active_note(t, n_e);
                if (!v || !v->gate || v->stage != 1u || v->env != env ||
                    v->ph[0] != ph0 || v->ph[1] != ph1 ||
                    v->s[4] != s4 || v->s[5] != s5 ||
                    v->s[6] != s6 || v->s[7] != s7) {
                    long_phrase_event_fail(b, phase, events_ok);
                } else {
                    reattack_env = env;
                    reattack_at = b + 1u;
                }
            }
        } else if (phase == 248u) {
            trk_note_on(t, n_f, 127);
            v = find_active_note(t, n_f);
            if (!v || !v->gate)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 256u) {
            trk_note_off(t, n_e);      /* stale off cannot kill n_f */
            v = find_active_note(t, n_f);
            if (!v || !v->gate)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 264u) {
            trk_note_off(t, n_f);
            v = find_active_note(t, n_f);
            if (!v || v->gate || v->stage != 3u)
                long_phrase_event_fail(b, phase, events_ok);
        } else if (phase == 384u) {
            /* Another reattack after a longer release interval. */
            v = find_active_note(t, n_f);
            if (!v || v->stage != 3u || v->env <= 0) {
                long_phrase_event_fail(b, phase, events_ok);
            } else {
                int32_t env = v->env;
                trk_note_on(t, n_g, 112);
                v = find_active_note(t, n_g);
                if (!v || !v->gate || v->stage != 1u || v->env != env) {
                    long_phrase_event_fail(b, phase, events_ok);
                } else {
                    reattack_env = env;
                    reattack_at = b + 1u;
                }
            }
        } else if (phase == 448u) {
            trk_note_off(t, n_g);
            v = find_active_note(t, n_g);
            if (!v || v->gate || v->stage != 3u)
                long_phrase_event_fail(b, phase, events_ok);
        }

        memset(out, 0, sizeof out);
        mod_begin(t);
        track_render(t, out, CTL);
        mod_end(t);
#if FELUCCA_CPU2
        track_lfo_end(t);
#endif

        for (i = 0; i < CTL; i++) {
            uint32_t x = (uint32_t)out[i];
            int32_t aout = x & 0x80000000u ? (int32_t)(~x + 1u) : (int32_t)x;
            for (k = 0; k < 4u; k++) {
                r.hash ^= (x >> (8u * k)) & 0xffu;
                r.hash *= 1099511628211ull;
            }
            if (aout > r.peak) r.peak = aout;
        }
        v = &t->v[0];
        if (v->active) {
            if (v->env < r.env_min) r.env_min = v->env;
            if (v->env > r.env_max) r.env_max = v->env;
            for (k = 4; k < 8u; k++) {
                int32_t aout = v->s[k] < 0 ? -v->s[k] : v->s[k];
                if (aout > r.state_max) r.state_max = aout;
            }
        }
    }
    if (reattack_at != UINT32_MAX)
        long_phrase_event_fail(b, b % 768u, events_ok);
    r.clamp_hits = filter_clamp_hits;
    return r;
}



/*
 * Deterministic filter characterization. This validates the implemented
 * digital filter's own impulse/step response and control direction; it is
 * deliberately not presented as a match to an original MC-202 circuit.
 */
typedef struct {
    double low, mid, high, peak;
    int32_t output_peak;
    int32_t state_peak;
    uint64_t clamps;
} cpu202_response_t;

static double cpu202_impulse_mag(int cutoff, int resonance, double frequency,
                                 int32_t *output_peak, int32_t *state_peak,
                                 uint64_t *clamps)
{
    enum { SAMPLES = 8192 };
    tsvf_t a, b;
    int32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0, feedback_state = 0;
    double re = 0.0, im = 0.0;
    int n;
    *output_peak = 0;
    *state_peak = 0;
    *clamps = 0;
    cpu202_filter_coeff(&a, &b, cutoff << 8);
    for (n = 0; n < SAMPLES; n++) {
        int32_t input = n == 0 ? 8192 : 0;
        int32_t y = cpu202_filter_sample(input, &a, &b,
                                         &s1, &s2, &s3, &s4,
                                         &feedback_state, resonance);
        int32_t ay = y < 0 ? -y : y;
        int32_t states[4] = {s1, s2, s3, s4};
        int j;
        if (ay > *output_peak) *output_peak = ay;
        for (j = 0; j < 4; j++) {
            int32_t as = states[j] < 0 ? -states[j] : states[j];
            if (as > *state_peak) *state_peak = as;
        }
        if (s1 == 150000 || s1 == -150000 ||
            s2 == 150000 || s2 == -150000 ||
            s3 == 150000 || s3 == -150000 ||
            s4 == 150000 || s4 == -150000)
            (*clamps)++;
        {
            double angle = 6.2831853071795864769 * frequency * n;
            re += (double)y * cos(angle);
            im -= (double)y * sin(angle);
        }
    }
    return sqrt(re * re + im * im) / 8192.0;
}

static cpu202_response_t cpu202_measure_response(int cutoff, int resonance)
{
    static const double sweep[] = {
        0.005, 0.01, 0.02, 0.035, 0.05, 0.07, 0.09, 0.12,
        0.16, 0.20, 0.25, 0.30, 0.35, 0.40
    };
    cpu202_response_t r = {0};
    size_t i;
    for (i = 0; i < sizeof sweep / sizeof sweep[0]; i++) {
        int32_t op, sp;
        uint64_t clamps;
        double mag = cpu202_impulse_mag(cutoff, resonance, sweep[i],
                                        &op, &sp, &clamps);
        if (i == 0) r.low = mag;
        if (i == 4) r.mid = mag;
        if (i == 11) r.high = mag;
        if (mag > r.peak) r.peak = mag;
        if (op > r.output_peak) r.output_peak = op;
        if (sp > r.state_peak) r.state_peak = sp;
        r.clamps += clamps;
    }
    return r;
}

#if CPU202_FILTER_OTA_CASCADE
static void test_cpu202_ota_table_calibration(void)
{
    double max_error = 0.0;
    double max_fractional_error = 0.0;
    unsigned i, worst_index = 0, worst_fraction = 0;
    for (i = 0; i < 128; ++i) {
        double alpha = (double)CPU202_OTA_ALPHA_Q15[i] / 32768.0;
        double hz = 30.0 * pow(16000.0 / 30.0, (double)i / 127.0);
        double w = 6.2831853071795864769 * hz / FS;
        double c = 2.0 * alpha - 1.0;
        double numerator = 2.0 * alpha * cos(w * 0.5);
        double denominator = sqrt(1.0 + c * c + 2.0 * c * cos(w));
        double magnitude = pow(numerator / denominator, 4.0);
        double error = fabs(magnitude - 0.7071067811865476);
        if (error > max_error)
            max_error = error;
    }
    for (i = 0; i < 127; ++i) {
        unsigned fraction;
        for (fraction = 0; fraction < 256; ++fraction) {
            int32_t alpha_q15 = CPU202_OTA_ALPHA_Q15[i];
            alpha_q15 += ((int32_t)CPU202_OTA_ALPHA_Q15[i + 1] - alpha_q15) *
                         (int32_t)fraction >> 8;
            {
                double alpha = (double)alpha_q15 / 32768.0;
                double index = (double)i + (double)fraction / 256.0;
                double hz = 30.0 * pow(16000.0 / 30.0, index / 127.0);
                double w = 6.2831853071795864769 * hz / FS;
                double c = 2.0 * alpha - 1.0;
                double numerator = 2.0 * alpha * cos(w * 0.5);
                double denominator = sqrt(1.0 + c * c + 2.0 * c * cos(w));
                double magnitude = pow(numerator / denominator, 4.0);
                double error = fabs(magnitude - 0.7071067811865476);
                if (error > max_fractional_error) {
                    max_fractional_error = error;
                    worst_index = i;
                    worst_fraction = fraction;
                }
            }
        }
    }
    printf("  OTA table: 128 integer cutoffs max error=%.6f; 32,512 interpolated points max error=%.6f at %u+%u/256\n",
           max_error, max_fractional_error, worst_index, worst_fraction);
    check(max_error < 0.001,
          "Q15 OTA coefficient table is calibrated across all 128 cutoffs at 44.1 kHz");
    check(max_fractional_error < 0.004,
          "linear Q15 coefficient interpolation stays within 0.004 of -3 dB across the cutoff range");
}
#endif

static void test_cpu202_filter_response(void)
{
    cpu202_response_t low_cut = cpu202_measure_response(32, 0);
    cpu202_response_t nominal = cpu202_measure_response(64, 0);
    cpu202_response_t high_cut = cpu202_measure_response(112, 0);
    cpu202_response_t resonant = cpu202_measure_response(64, cpu202_resonance(84));
    tsvf_t a, b;
    int32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0, feedback_state = 0;
    int32_t step_peak = 0, step_final = 0;
    uint64_t step_clamps = 0;
    int n;

    puts("\nCPU-202 digital filter response characterization:");
#if CPU202_FILTER_OTA_CASCADE
    test_cpu202_ota_table_calibration();
#endif
    printf("  cutoff32: low=%.5f mid=%.5f high=%.5f peak=%.5f state=%ld\n",
           low_cut.low, low_cut.mid, low_cut.high, low_cut.peak,
           (long)low_cut.state_peak);
    printf("  cutoff64: low=%.5f mid=%.5f high=%.5f peak=%.5f state=%ld\n",
           nominal.low, nominal.mid, nominal.high, nominal.peak,
           (long)nominal.state_peak);
    printf("  cutoff112: low=%.5f mid=%.5f high=%.5f peak=%.5f state=%ld\n",
           high_cut.low, high_cut.mid, high_cut.high, high_cut.peak,
           (long)high_cut.state_peak);
    printf("  RES84: low=%.5f mid=%.5f high=%.5f peak=%.5f state=%ld\n",
           resonant.low, resonant.mid, resonant.high, resonant.peak,
           (long)resonant.state_peak);

    check(nominal.low > nominal.high * 4.0,
          "zero-resonance impulse response has low-pass attenuation");
    check(low_cut.mid < high_cut.mid,
          "raising cutoff increases response at a fixed mid-band frequency");
    check(resonant.peak > nominal.peak * 1.02,
          "RES84 produces measurable resonant emphasis over zero resonance");
    check(low_cut.clamps == 0 && nominal.clamps == 0 &&
          high_cut.clamps == 0 && resonant.clamps == 0 &&
          low_cut.state_peak < 150000 && nominal.state_peak < 150000 &&
          high_cut.state_peak < 150000 && resonant.state_peak < 150000,
          "impulse responses remain below filter state clamps");
    check(low_cut.output_peak < 32768 && nominal.output_peak < 32768 &&
          high_cut.output_peak < 32768 && resonant.output_peak < 32768,
          "impulse response output remains bounded by softclip");

    cpu202_filter_coeff(&a, &b, 64 << 8);
    for (n = 0; n < 8192; n++) {
        int32_t y = cpu202_filter_sample(8192, &a, &b,
                                         &s1, &s2, &s3, &s4,
                                         &feedback_state, 0);
        int32_t ay = y < 0 ? -y : y;
        if (ay > step_peak) step_peak = ay;
        if (n >= 7680) step_final += y;
        if (s1 == 150000 || s1 == -150000 ||
            s2 == 150000 || s2 == -150000 ||
            s3 == 150000 || s3 == -150000 ||
            s4 == 150000 || s4 == -150000)
            step_clamps++;
    }
    step_final /= 512;
    printf("  step: peak=%ld final_mean=%ld clamps=%llu\n",
           (long)step_peak, (long)step_final,
           (unsigned long long)step_clamps);
    check(step_final > 7000 && step_final < 9000,
          "zero-resonance step response settles near unity DC gain");
    check(step_peak < 32768 && step_clamps == 0,
          "step response remains bounded and clamp-free");
}


int main(void)
{
    test_cpu202_filter_response();

    const uint32_t blocks = 2400;
    render_result_t dry = render_track(0, 0, 0, 0, 0, 0, 84, 127, blocks);
    render_result_t fixed = render_track(127, 0, 0, 0, 0, 0, 84, 127, blocks);
    render_result_t matrix_lfo = render_track(0, 1, 0, 127, 0, 0, 84, 127, blocks);
    render_result_t matrix_env = render_track(0, 0, 1, 127, 0, 0, 84, 127, blocks);
    render_result_t all = render_track(127, 1, 1, 127, 0, 0, 84, 127, blocks);

    puts("production track_render integration (2400 blocks; CPU-202 RES84 DRIVE127):");
    printf("  dry          hash=%016llx peak=%ld env=%ld..%ld lfo=%ld..%ld state=%ld clamps=%llu\n",
           (unsigned long long)dry.hash, (long)dry.peak, (long)dry.env_min, (long)dry.env_max,
           (long)dry.lfo_min, (long)dry.lfo_max, (long)dry.state_max,
           (unsigned long long)dry.clamp_hits);
    printf("  fixed routes hash=%016llx peak=%ld env=%ld..%ld lfo=%ld..%ld state=%ld clamps=%llu\n",
           (unsigned long long)fixed.hash, (long)fixed.peak, (long)fixed.env_min, (long)fixed.env_max,
           (long)fixed.lfo_min, (long)fixed.lfo_max, (long)fixed.state_max,
           (unsigned long long)fixed.clamp_hits);
    printf("  matrix LFO   hash=%016llx peak=%ld env=%ld..%ld lfo=%ld..%ld state=%ld clamps=%llu\n",
           (unsigned long long)matrix_lfo.hash, (long)matrix_lfo.peak, (long)matrix_lfo.env_min, (long)matrix_lfo.env_max,
           (long)matrix_lfo.lfo_min, (long)matrix_lfo.lfo_max, (long)matrix_lfo.state_max,
           (unsigned long long)matrix_lfo.clamp_hits);
    printf("  matrix ENV   hash=%016llx peak=%ld env=%ld..%ld lfo=%ld..%ld state=%ld clamps=%llu\n",
           (unsigned long long)matrix_env.hash, (long)matrix_env.peak, (long)matrix_env.env_min, (long)matrix_env.env_max,
           (long)matrix_env.lfo_min, (long)matrix_env.lfo_max, (long)matrix_env.state_max,
           (unsigned long long)matrix_env.clamp_hits);
    printf("  all routes   hash=%016llx peak=%ld env=%ld..%ld lfo=%ld..%ld state=%ld clamps=%llu\n",
           (unsigned long long)all.hash, (long)all.peak, (long)all.env_min, (long)all.env_max,
           (long)all.lfo_min, (long)all.lfo_max, (long)all.state_max,
           (unsigned long long)all.clamp_hits);

    check(dry.env_min < dry.env_max, "track_render advances the real ADSR envelope");
    check(dry.lfo_min < dry.lfo_max, "track_render advances the real LFO phase and waveform");
    check(different(dry, fixed), "fixed LFO/ENV cutoff routings affect CPU-202 output");
    check(different(dry, matrix_lfo), "modulation-matrix LFO -> CUT affects CPU-202 output");
    check(different(dry, matrix_env), "modulation-matrix ENV -> CUT affects CPU-202 output");
    check(different(fixed, all), "matrix modulation adds to the fixed LFO/ENV routings");
    check(different(matrix_lfo, matrix_env) && different(matrix_lfo, all) &&
          different(matrix_env, all),
          "LFO, ENV and combined matrix routes produce distinct output");
    check(dry.peak > 0 && fixed.peak > 0 && matrix_lfo.peak > 0 &&
          matrix_env.peak > 0 && all.peak > 0,
          "all production track_render scenarios produce non-silent output");
    check(dry.peak < 2000000 && fixed.peak < 2000000 &&
          matrix_lfo.peak < 2000000 && matrix_env.peak < 2000000 &&
          all.peak < 2000000,
          "all production track_render output peaks remain bounded");
    check(dry.clamp_hits == 0 && fixed.clamp_hits == 0 &&
          matrix_lfo.clamp_hits == 0 && matrix_env.clamp_hits == 0 &&
          all.clamp_hits == 0,
          "all production track_render scenarios remain free of filter-state clamps");
    check(dry.state_max < 150000 && fixed.state_max < 150000 &&
          matrix_lfo.state_max < 150000 && matrix_env.state_max < 150000 &&
          all.state_max < 150000,
          "all production track_render filter states remain below the hard limit");

    /*
     * Integrated stress matrix: exercise production envelope/LFO advancement,
     * fixed cutoff routings and modulation-matrix routing over the resonance
     * and drive region already covered by the engine-level regressions.
     */
    {
        static const int resonances[] = {64, 72, 80, 84, 88, 92, 96};
        static const int drives[] = {0, 64, 127};
        static const struct {
            const char *name;
            int fixed_depth, matrix_lfo, matrix_env, matrix_depth;
        } scenarios[] = {
            {"dry",             0,   0, 0,   0},
            {"fixed-half",     64,   0, 0,   0},
            {"fixed-full",    127,   0, 0,   0},
            {"matrix-LFO",      0,   1, 0,  64},
            {"matrix-ENV",      0,   0, 1,  64},
            {"matrix-both",     0,   1, 1, 127},
            {"all-full",      127,   1, 1, 127}
        };
        uint32_t ri, di, si;
        uint32_t tested = 0;
        int stress_ok = 1;
        int32_t global_peak = 0, global_state = 0;
        uint64_t global_clamps = 0;

        puts("\nproduction track_render stress matrix (7 RES x 3 DRIVE x 7 routes; 2400 blocks/case):");
        for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
            for (di = 0; di < sizeof drives / sizeof drives[0]; di++) {
                int32_t combo_peak = 0, combo_state = 0;
                uint64_t combo_clamps = 0;
                for (si = 0; si < sizeof scenarios / sizeof scenarios[0]; si++) {
                    render_result_t x = render_track(
                        scenarios[si].fixed_depth,
                        scenarios[si].matrix_lfo,
                        scenarios[si].matrix_env,
                        scenarios[si].matrix_depth,
                        0, 0, resonances[ri], drives[di], blocks);
                    tested++;
                    if (x.peak > combo_peak) combo_peak = x.peak;
                    if (x.state_max > combo_state) combo_state = x.state_max;
                    combo_clamps += x.clamp_hits;
                    if (x.peak <= 0 || x.peak >= 2000000 ||
                        x.state_max >= 150000 || x.clamp_hits != 0) {
                        stress_ok = 0;
                        printf("  FAIL RES%d DRIVE%d %-12s peak=%ld state=%ld clamps=%llu\n",
                               resonances[ri], drives[di], scenarios[si].name,
                               (long)x.peak, (long)x.state_max,
                               (unsigned long long)x.clamp_hits);
                    }
                }
                if (combo_peak > global_peak) global_peak = combo_peak;
                if (combo_state > global_state) global_state = combo_state;
                global_clamps += combo_clamps;
                printf("  RES%02d DRIVE%03d max_peak=%ld max_state=%ld clamps=%llu\n",
                       resonances[ri], drives[di], (long)combo_peak,
                       (long)combo_state, (unsigned long long)combo_clamps);
            }
        }
        printf("  cases=%u global_peak=%ld global_state=%ld total_clamps=%llu\n",
               tested, (long)global_peak, (long)global_state,
               (unsigned long long)global_clamps);
        check(tested == 147, "stress matrix executes all 147 route/resonance/drive combinations");
        check(stress_ok, "all integrated stress cases remain non-silent, bounded and clamp-free");
    }

    /*
     * Engine-level FENV/KTRK now run inside the same real track_render path
     * as the host fixed routings and matrix. Use all signed FENV extremes and
     * low/mid/high keytrack, crossed with the complete routing/resonance/drive
     * matrix. A shorter render is sufficient here because the long 2400-block
     * host-only sweep above remains in place.
     */
    {
        static const int fenvs[] = {-64, 0, 63};
        static const int keytracks[] = {0, 64, 127};
        static const int resonances[] = {64, 72, 80, 84, 88, 92, 96};
        static const int drives[] = {0, 64, 127};
        static const struct {
            const char *name;
            int fixed_depth, matrix_lfo, matrix_env, matrix_depth;
        } scenarios[] = {
            {"dry",             0,   0, 0,   0},
            {"fixed-half",     64,   0, 0,   0},
            {"fixed-full",    127,   0, 0,   0},
            {"matrix-LFO",      0,   1, 0,  64},
            {"matrix-ENV",      0,   0, 1,  64},
            {"matrix-both",     0,   1, 1, 127},
            {"all-full",      127,   1, 1, 127}
        };
        const uint32_t stress_blocks = 600;
        uint32_t fi, ki, ri, di, si, tested = 0;
        int stress_ok = 1;
        int32_t global_peak = 0, global_state = 0;
        uint64_t global_clamps = 0;

        puts("\nproduction track_render FENV/KTRK interaction matrix "
             "(3 FENV x 3 KTRK x 7 RES x 3 DRIVE x 7 routes; 600 blocks/case):");
        for (fi = 0; fi < sizeof fenvs / sizeof fenvs[0]; fi++) {
            for (ki = 0; ki < sizeof keytracks / sizeof keytracks[0]; ki++) {
                int32_t pair_peak = 0, pair_state = 0;
                uint64_t pair_clamps = 0;
                for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
                    for (di = 0; di < sizeof drives / sizeof drives[0]; di++) {
                        for (si = 0; si < sizeof scenarios / sizeof scenarios[0]; si++) {
                            render_result_t x = render_track(
                                scenarios[si].fixed_depth,
                                scenarios[si].matrix_lfo,
                                scenarios[si].matrix_env,
                                scenarios[si].matrix_depth,
                                fenvs[fi], keytracks[ki],
                                resonances[ri], drives[di], stress_blocks);
                            tested++;
                            if (x.peak > pair_peak) pair_peak = x.peak;
                            if (x.state_max > pair_state) pair_state = x.state_max;
                            pair_clamps += x.clamp_hits;
                            if (x.peak <= 0 || x.peak >= 2000000 ||
                                x.state_max >= 150000 || x.clamp_hits != 0) {
                                stress_ok = 0;
                                printf("  FAIL FENV%+d KTRK%d RES%d DRIVE%d %-12s "
                                       "peak=%ld state=%ld clamps=%llu\n",
                                       fenvs[fi], keytracks[ki], resonances[ri],
                                       drives[di], scenarios[si].name,
                                       (long)x.peak, (long)x.state_max,
                                       (unsigned long long)x.clamp_hits);
                            }
                        }
                    }
                }
                if (pair_peak > global_peak) global_peak = pair_peak;
                if (pair_state > global_state) global_state = pair_state;
                global_clamps += pair_clamps;
                printf("  FENV%+03d KTRK%03d max_peak=%ld max_state=%ld clamps=%llu\n",
                       fenvs[fi], keytracks[ki], (long)pair_peak,
                       (long)pair_state, (unsigned long long)pair_clamps);
            }
        }
        printf("  cases=%u global_peak=%ld global_state=%ld total_clamps=%llu\n",
               tested, (long)global_peak, (long)global_state,
               (unsigned long long)global_clamps);
        check(tested == 1323, "FENV/KTRK interaction matrix executes all 1323 combinations");
        check(stress_ok, "engine FENV/KTRK plus host modulation remains bounded and clamp-free");
    }


    /*
     * Note lifecycle matrix: production trk_note_on/off, repeated held-note
     * retriggers, release-tail reattack, pitch jumps and short gates. Exercise
     * signed FENV / KTRK extremes with resonance, drive and two routing loads.
     */
    {
        static const int fenvs[] = {-64, 0, 63};
        static const int keytracks[] = {0, 64, 127};
        static const int resonances[] = {64, 84, 96};
        static const int drives[] = {0, 127};
        uint32_t fi, ki, ri, di, tested = 0;
        int events_ok_all = 1, render_ok = 1;
        int32_t global_peak = 0, global_state = 0;
        uint64_t global_clamps = 0;
        puts("\nproduction note transition matrix "
             "(3 FENV x 3 KTRK x 3 RES x 2 DRIVE x 2 routing loads; 900 blocks/case):");
        for (fi = 0; fi < sizeof fenvs / sizeof fenvs[0]; fi++) {
            for (ki = 0; ki < sizeof keytracks / sizeof keytracks[0]; ki++) {
                for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
                    for (di = 0; di < sizeof drives / sizeof drives[0]; di++) {
                        uint32_t route;
                        for (route = 0; route < 2u; route++) {
                            int event_ok;
                            render_result_t x = render_note_transitions(
                                fenvs[fi], keytracks[ki], resonances[ri],
                                drives[di], route ? 127 : 0, route, &event_ok);
                            tested++;
                            if (!event_ok)
                                events_ok_all = 0;
                            if (x.peak <= 0 || x.peak >= 2000000 ||
                                x.state_max >= 150000 || x.clamp_hits != 0)
                                render_ok = 0;
                            if (x.peak > global_peak) global_peak = x.peak;
                            if (x.state_max > global_state) global_state = x.state_max;
                            global_clamps += x.clamp_hits;
                            if (!event_ok || x.peak <= 0 || x.peak >= 2000000 ||
                                x.state_max >= 150000 || x.clamp_hits != 0)
                                printf("  FAIL FENV%+d KTRK%d RES%d DRIVE%d route%u "
                                       "events=%d peak=%ld state=%ld clamps=%llu\n",
                                       fenvs[fi], keytracks[ki], resonances[ri],
                                       drives[di], route, event_ok, (long)x.peak,
                                       (long)x.state_max, (unsigned long long)x.clamp_hits);
                        }
                    }
                }
            }
        }
        printf("  cases=%u global_peak=%ld global_state=%ld total_clamps=%llu\n",
               tested, (long)global_peak, (long)global_state,
               (unsigned long long)global_clamps);
        check(tested == 108, "note transition matrix executes all 108 combinations");
        check(events_ok_all, "production note-on/off, retrigger preservation and release-tail reattack behave correctly");
        check(render_ok, "note transition renders remain non-silent, bounded and clamp-free");
    }


    /*
     * Long phrase regression: eight 768-block phrases per case. Every phrase
     * includes held retriggers, rapid pitch jumps, stale note-offs, short note
     * gates and reattacks while the previous release tail is still sounding.
     * Full host LFO/ENV + matrix cutoff modulation remains active throughout.
     */
    {
        static const int fenvs[] = {-64, 0, 63};
        static const int keytracks[] = {0, 64, 127};
        static const int resonances[] = {84, 96};
        static const int drives[] = {64, 127};
        uint32_t fi, ki, ri, di, tested = 0;
        int events_ok_all = 1, render_ok = 1;
        int32_t global_peak = 0, global_state = 0;
        uint64_t global_clamps = 0;
        puts("\nproduction long-phrase stress "
             "(3 FENV x 3 KTRK x 2 RES x 2 DRIVE; 6144 blocks/case):");
        for (fi = 0; fi < sizeof fenvs / sizeof fenvs[0]; fi++) {
            for (ki = 0; ki < sizeof keytracks / sizeof keytracks[0]; ki++) {
                for (ri = 0; ri < sizeof resonances / sizeof resonances[0]; ri++) {
                    for (di = 0; di < sizeof drives / sizeof drives[0]; di++) {
                        int event_ok;
                        render_result_t x = render_long_phrase(
                            fenvs[fi], keytracks[ki], resonances[ri],
                            drives[di], &event_ok);
                        tested++;
                        if (!event_ok) events_ok_all = 0;
                        if (x.peak <= 0 || x.peak >= 2000000 ||
                            x.state_max >= 150000 || x.clamp_hits != 0)
                            render_ok = 0;
                        if (x.peak > global_peak) global_peak = x.peak;
                        if (x.state_max > global_state) global_state = x.state_max;
                        global_clamps += x.clamp_hits;
                        if (!event_ok || x.peak <= 0 || x.peak >= 2000000 ||
                            x.state_max >= 150000 || x.clamp_hits != 0)
                            printf("  FAIL FENV%+d KTRK%d RES%d DRIVE%d "
                                   "events=%d peak=%ld state=%ld clamps=%llu\n",
                                   fenvs[fi], keytracks[ki], resonances[ri],
                                   drives[di], event_ok, (long)x.peak,
                                   (long)x.state_max, (unsigned long long)x.clamp_hits);
                    }
                }
            }
        }
        printf("  cases=%u global_peak=%ld global_state=%ld total_clamps=%llu\n",
               tested, (long)global_peak, (long)global_state,
               (unsigned long long)global_clamps);
        check(tested == 36, "long-phrase matrix executes all 36 combinations");
        check(events_ok_all, "long phrases preserve release-tail retriggers and rapid note-event semantics");
        check(render_ok, "long-phrase renders remain non-silent, bounded and clamp-free");
    }

    printf("\nCPU202 track_render integration: %s (%d failures)\n",
           failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
