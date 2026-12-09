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
#ifndef CPU202_FILTER_OTA_CASCADE
#define CPU202_FILTER_OTA_CASCADE 0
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
#if CPU202_EXPERIMENT_MAPPING == 4
    /* Full knob travel, quadratic taper, with the maximum coefficient set
       to the RES 84 value that remained clamp-free in the high-modulation
       12,000-block stress test. */
    return (int32_t)(((int64_t)value * value * CPU202_RESONANCE_MAX *
                      84ll * 84ll + (127ll * 127ll * 127ll * 127ll / 2)) /
                     (127ll * 127ll * 127ll * 127ll));
#elif CPU202_EXPERIMENT_MAPPING == 2
    /* Smooth quadratic taper: full knob travel, lower loop gain near the top. */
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
#if CPU202_FILTER_OTA_CASCADE
    int32_t i, alpha;
    cutoff = clamp(cutoff, 0, 127 << 8);
    i = cutoff >> 8;
    alpha = CPU202_OTA_ALPHA_Q15[i];
    if (i < 127)
        alpha += ((int32_t)(CPU202_OTA_ALPHA_Q15[i + 1] - alpha) *
                  (cutoff & 255)) >> 8;
    /* Reuse the first coefficient slot so the default filter's interface and
       host tests stay identical. The OTA candidate has one coefficient. */
    a->a1 = alpha;
    b->a1 = 0;
#else
    tsvf_coef_k(a, cutoff, CPU202_K_BUTTERWORTH_1);
    tsvf_coef_k(b, cutoff, CPU202_K_BUTTERWORTH_2);
#endif
}

#if CPU202_FILTER_OTA_CASCADE
static inline int32_t cpu202_ota_stage(int32_t input, int32_t alpha,
                                       int32_t *state)
{
    int64_t acc = (int64_t)alpha * input +
                  (int64_t)(32768 - alpha) * *state;
    acc += acc >= 0 ? 16384 : -16384;
    {
        int32_t output = (int32_t)(acc / 32768);
        *state = clamp(2 * output - *state, -150000, 150000);
        CPU202_FILTER_STATE_HIT(*state);
        return output;
    }
}
#endif

static inline int32_t cpu202_filter_sample(int32_t input,
                                           const tsvf_t *a,
                                           const tsvf_t *b,
                                           int32_t *s1, int32_t *s2,
                                           int32_t *s3, int32_t *s4,
                                           int32_t *feedback_state,
                                           int32_t resonance)
{
#if CPU202_FILTER_OTA_CASCADE
    int32_t feedback = (int32_t)(((int64_t)*feedback_state * resonance) >> 15);
    int32_t x = clamp(input - feedback, -120000, 120000);
    int32_t y = cpu202_ota_stage(x, a->a1, s1);
    (void)b;
    y = cpu202_ota_stage(y, a->a1, s2);
    y = cpu202_ota_stage(y, a->a1, s3);
    y = cpu202_ota_stage(y, a->a1, s4);
    *feedback_state = y;
#else
    int32_t feedback = (int32_t)(((int64_t)*s4 * resonance) >> 15);
    int32_t x = clamp(input - feedback, -120000, 120000);
    int32_t y = tsvf_lp(a, x, s1, s2);
    CPU202_FILTER_STATE_HIT(*s1);
    CPU202_FILTER_STATE_HIT(*s2);
    y = tsvf_lp(b, y, s3, s4);
    CPU202_FILTER_STATE_HIT(*s3);
    CPU202_FILTER_STATE_HIT(*s4);
    (void)feedback_state;
#endif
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
    int32_t feedback_state = v->s[3];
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
                                 &s1, &s2, &s3, &s4, &feedback_state,
                                 resonance);
        out[i] += voice_amp(y, m, i) * 2;
    }
    v->ph[0] = ph;
    v->ph[1] = subph;
    v->s[3] = feedback_state;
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
    .keep = CPU202_FILTER_OTA_CASCADE ? 0xF8 : 0xF0,
    .note_on = cpu202_note_on,
    .render = cpu202_render,
};
