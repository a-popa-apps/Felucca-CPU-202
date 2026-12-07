/* SPDX-License-Identifier: GPL-3.0-only
 * CPU-202: first-pass mono oscillator and four-stage low-pass prototype.
 *
 * The four cascaded nonlinear one-pole stages are an engineering prototype,
 * not a claim of a component-accurate Roland IR3109/BA662 model. The filter
 * topology and calibration must be measured/listened against reference
 * hardware before calling this an MC-202 recreation.
 */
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

/* SVF_G is the shared, sample-rate-specific tangent table. Convert its
   Q12 tangent to a bounded one-pole coefficient in Q15. */
static inline int32_t cpu202_alpha(int32_t cutoff)
{
    uint32_t i = (uint32_t)clamp(cutoff >> 8, 0, 127);
    uint32_t g = (uint32_t)SVF_G[i];
    if (i < 127u)
        g += (uint32_t)(((int32_t)SVF_G[i + 1u] - (int32_t)g) *
                        (cutoff & 255) >> 8);
    if (g > 32768u)
        g = 32768u;
    return (int32_t)((g << 15) / (4096u + g));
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
    int32_t cutoff;
    int32_t alpha = cpu202_alpha(cutoff);
    int32_t resonance = p[P_E4] * 245 / 127; /* feedback, capped below unity */
    int32_t drive = p[P_E5];
    int32_t submix = p[P_E2] * 258;
    int32_t mainmix = 32767 - submix;
    int32_t keytrack = p[P_E7];
    /* The host ADSR is the first-pass filter envelope source; a dedicated
       filter ADSR is a later milestone, not yet exposed by this prototype. */
    cutoff = (p[P_E3] << 8) + m->cutoff +
             ((p[P_E6] * m->envq15) >> 7) +
             (int32_t)(((int64_t)keytrack * (v->pitch16 - 60 * 16) * 16) / 127);
    alpha = cpu202_alpha(cutoff);

    for (i = 0; i < n; i++) {
        int32_t osc, sub, x, fb, y;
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
        fb = (int32_t)(((int64_t)s4 * resonance) >> 8);
        x = clamp(x - fb, -120000, 120000);
        s1 += (int32_t)(((int64_t)(x - s1) * alpha) >> 15);
        s2 += (int32_t)(((int64_t)(s1 - s2) * alpha) >> 15);
        s3 += (int32_t)(((int64_t)(s2 - s3) * alpha) >> 15);
        s4 += (int32_t)(((int64_t)(s3 - s4) * alpha) >> 15);
        y = softclip(s4);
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
    .name = "CPU-202",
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
