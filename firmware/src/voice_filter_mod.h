/* SPDX-License-Identifier: GPL-3.0-only
 * Shared fixed-routing cutoff modulation used by voice.c and host tests.
 */
#ifndef FELUCCA_VOICE_FILTER_MOD_H
#define FELUCCA_VOICE_FILTER_MOD_H

#include <stdint.h>

/* Keep the host's LFO, envelope and velocity-accent cutoff routing in one
 * implementation so regression tests exercise the same arithmetic as voice.c. */
static inline int32_t voice_filter_cutoff_mod(int32_t lfo, int32_t lfo_depth,
                                              int32_t envq15, int32_t env_depth,
                                              int accent)
{
    int32_t cutoff = ((lfo * lfo_depth) >> 7) +
                     ((envq15 * env_depth) >> 7);
    if (accent)
        cutoff += (envq15 * 24) >> 7;
    return cutoff;
}

#endif
