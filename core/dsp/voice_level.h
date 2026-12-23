// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The gain that brings quiet decoded voice up to an ordinary level, for the speaker (docs/spec/p25.md 5).
//
// A decoder plays a call at the level its sender encoded. Networks and consoles feed some of them far under what a
// handheld's microphone gives, and one volume step can't suit both. This follows the voice's peaks and asks for the gain
// that takes them to VLEVEL_TARGET, never under unity: voice already at that level plays as decoded. The gain goes
// through the peak limiter (miclimit.h), which keeps it under full scale and ramps it up.
//
// The level rises at once with a louder block, so the gain never lifts one past the target. It falls slowly while
// there is speech and much more slowly in the pauses, so the background isn't pumped up between words.
//
// Header only and allocation free: an audio callback runs it on its own blocks.
#ifndef VOICE_LEVEL_H
#define VOICE_LEVEL_H

#include <stdbool.h>
#include <stdint.h>
#include "miclimit.h"

#define VLEVEL_TARGET		16384u	// the peaks' level wanted, -6 dBFS: what speech at an ordinary level decodes to
#define VLEVEL_MAX_DB		24	// the most gain asked for
#define VLEVEL_START		(VLEVEL_TARGET / 4u)	// a call starts at 12 dB of gain or more: a quiet one is heard at once
#define VLEVEL_FLOOR		64u	// blocks with no sample over this say nothing about the voice
#define VLEVEL_PAUSE_SHIFT	3	// a block 18 dB under the level is a pause
#define VLEVEL_FALL_SHIFT	6	// a block of speech lowers the level by 1/64 at most, about 7 dB a second
#define VLEVEL_FALL_PAUSE_SHIFT	9	// a pause by 1/512, under 1 dB a second: a much quieter talker is still followed

typedef struct {
	uint32_t peak_q8;	// the voice's peak level, Q8 (0: nothing heard yet)
} voice_level_t;

// A new call: a level learned from a quiet call holds, one from a loud call goes back to the start
static inline void voice_level_start(voice_level_t *l)
{
	if (l->peak_q8 == 0 || l->peak_q8 > VLEVEL_START * 256u) {
		l->peak_q8 = VLEVEL_START * 256u;
	}
}

// The gain for the level as it is, Q8, MICLIMIT_UNITY or more
static inline uint16_t voice_level_gain_q8(const voice_level_t *l)
{
	uint32_t level = l->peak_q8 / 256u;
	uint32_t most = miclimit_db_q8(VLEVEL_MAX_DB);
	uint32_t gain = VLEVEL_TARGET * 256u / (level != 0 ? level : 1u);
	return (uint16_t)(gain < MICLIMIT_UNITY ? MICLIMIT_UNITY : gain > most ? most : gain);
}

// Follows the decoded block and returns the gain for it
static inline uint16_t voice_level_block(voice_level_t *l, const int16_t *pcm, uint16_t n)
{
	uint32_t peak = 0;
	for (uint16_t i = 0; i < n; i++) {
		int32_t v = pcm[i];
		uint32_t a = (uint32_t)(v < 0 ? -v : v);
		peak = a > peak ? a : peak;
	}
	if (l->peak_q8 == 0) {
		voice_level_start(l);
	}
	if (peak * 256u > l->peak_q8) {
		l->peak_q8 = peak * 256u;
	} else if (peak > VLEVEL_FLOOR) {
		bool pause = peak * 256u < l->peak_q8 >> VLEVEL_PAUSE_SHIFT;
		l->peak_q8 -= l->peak_q8 >> (pause ? VLEVEL_FALL_PAUSE_SHIFT : VLEVEL_FALL_SHIFT);
	}
	return voice_level_gain_q8(l);
}

// Two Q8 gains as one, held to what a Q8 gain can say
static inline uint16_t voice_level_mul_q8(uint16_t a, uint16_t b)
{
	uint32_t g = (uint32_t)a * b / 256u;
	return (uint16_t)(g > 0xFFFFu ? 0xFFFFu : g);
}

// The gain to give miclimit_play_block with the block: set_q8 (the board's) times the level's. Between calls it is the
// gain the next one starts at, so the limiter doesn't ramp up to it from unity
static inline uint16_t voice_level_play_q8(voice_level_t *l, uint16_t set_q8, bool playing, const int16_t *pcm, uint16_t n)
{
	if (!playing) {
		voice_level_start(l);
		return voice_level_mul_q8(set_q8, voice_level_gain_q8(l));
	}
	return voice_level_mul_q8(set_q8, voice_level_block(l, pcm, n));
}

#endif
