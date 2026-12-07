/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Sound categories (1.2, Discussion #90): every sound in the PRESETS list belongs to one, so KNOB 4 (LIST) can show
 * only the basses, the pads, .. (ui.c list_mode). Factory presets: a static table here (a letter per preset, in the
 * engine's preset order); user presets: a byte of their record (upreset.c up_cat, set on the NAME screen when saving
 * or renaming, ui_name.c). Included by ui.c and upreset.c (the host build of the user presets needs the numbers only).
 * The numbers are stored (a user preset's record, the editor's UP_LIST / UP_GET / UP_PUT): append-only. CAT_NONE is a
 * record of before (or the editor's without one): its category follows from its engine (cat_of_engine) */
#ifndef FELUCCA_CATEGORY
#define FELUCCA_CATEGORY 1
enum { CAT_NONE, CAT_BASS, CAT_LEAD, CAT_PAD, CAT_PLUCK, CAT_KEYS, CAT_DRUM, CAT_FX, CAT_OTHER, CAT_N };
static const char *const CAT_NAME[CAT_N] = {"-", "BASS", "LEAD", "PAD", "PLUCK", "KEYS", "DRUM", "FX", "OTHER"};
/* DRUM and (when built) SLICE are kits; CPU-202 is a synth even when it occupies engine 13. */
static uint32_t cat_of_engine(uint32_t e)
{
    return e == 10u || (FELUCCA_SLICE && e == 13u) ? CAT_DRUM : CAT_OTHER;
}

#ifndef UP_HOST
/* the factory presets' categories: per engine number (engines.c ENGINES[]), a letter per preset in its order (B BASS,
 * L LEAD, P PAD, U PLUCK, K KEYS, D DRUM, F FX, O OTHER); a preset past its string (DIGITAL's, FELUCCA_FM4 builds
 * only; SAMPLE's retired PERC, past SMP_NPRESETS): its engine's (cat_of_engine). tests/ui_test.c checks every string
 * against its engine's preset count. A preset's category is a hint for browsing: nothing else reads it */
static const char *const PRESET_CAT[16] = {
    [0] = "LPBPBKLBULLP",             /* ANALOG */
    [1] = "",                         /* DIGITAL (retired) */
    [2] = "LKPLUU",                   /* PHASE */
    [3] = "LBLLL",                    /* LOFI */
    [4] = "KKLL",                     /* SAMPLE */
    [5] = "PLBF",                     /* VOICE */
    [6] = "BLLUP",                    /* TRIO */
    [7] = "KKKKK",                    /* WHEEL */
    [8] = "PFPP",                     /* GRAIN */
    [9] = "UUUPUDDPU",                /* PHYS */
    [10] = "DDDD",                    /* DRUM */
    [11] = "FFFF",                    /* NOISE */
    [12] = "KUBLPUKU",                /* FM6 */
#if FELUCCA_SLICE
    [13] = "DD",                      /* SLICE */
#endif
#if FELUCCA_ADPCM
    [14] = "LLBBKKPD",                /* ADPCM */
#endif
    [ENGI_CPU202] = "OBB",            /* CPU-202: INIT, ACID, BASS */
};
static uint32_t preset_cat(uint32_t e, uint32_t k)    /* factory preset k of engine e */
{
    static const char L[] = "?BLPUKDFO";               /* (a letter's index is its CAT_*) */
    const char *s = e < NELEM(PRESET_CAT) && PRESET_CAT[e] ? PRESET_CAT[e] : "";
    uint32_t i, c;
    for (i = 0; i < k && s[i]; i++)
        ;
    for (c = 1; s[i] && L[c] && L[c] != s[i]; c++)
        ;
    return s[i] && L[c] ? c : cat_of_engine(e);
}
#endif
#endif
