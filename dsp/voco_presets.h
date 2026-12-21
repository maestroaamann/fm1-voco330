/* SPDX-License-Identifier: MPL-2.0 */
/* VOCO-330 32 Factory Presets (P00 .. P31):
 *   P00-P11 : Classic 16-Band Vocoders (VP-330, Daft, Kraftwerk, Talkbox, Beat, Shift)
 *   P12-P21 : Roland VP-330 Human Voice Choirs & Lush Strings
 *   P22-P31 : Hybrid Vocoder + Choir + String Studio Patches */
#pragma once
#include "voco_dsp.h"

#define VCP(nm, vl, cl, sl, ct, src, phr, pr, sh, q, er, sib, dm, \
            cw, sub, det, br, aa, ar, vr, vd, vdl, gl, vm, \
            ens, dlm, dlt, rm, rs, sp) \
    { nm, vl, cl, sl, ct, src, phr, pr, sh, q, er, sib, dm, \
      cw, sub, det, br, aa, ar, vr, vd, vdl, gl, vm, \
      ens, dlm, dlt, rm, rs, sp, {0,0,0,0,0,0,0} }

static const voco_preset_t VOCO_FACTORY[VOCO_NFACTORY] = {
    /* ============ P00 - P11: 16-BAND VOCODERS ============ */
    VCP("VP-330 VOCO", 96, 18, 12, 48, VOCO_SRC_AUTO, VOCO_PHR_VOWELS, 46,   0, 56, 26, 52,  0,
        VOCO_CAR_BUZZ,  22, 24, 72,  8, 36, 44,  8, 42,  0, 0,
        VOCO_ENS_I,  14, 48, 36, 62, 60),

    VCP("DAFT ROBOT",  100,  0,  0, 50, VOCO_SRC_AUTO, VOCO_PHR_DAFT,   62,   0, 74, 14, 68,  0,
        VOCO_CAR_BUZZ,  34, 16, 86,  2, 22, 42,  0, 40,  0, 0,
        VOCO_ENS_I,  16, 42, 24, 46, 44),

    VCP("KRAFTWERK",   100,  0,  0, 40, VOCO_SRC_AUTO, VOCO_PHR_ROBOT,  50,  -2, 68, 18, 56,  0,
        VOCO_CAR_SAW,   42, 12, 78,  0, 24, 40,  0, 40,  0, 0,
        VOCO_ENS_OFF, 24, 52, 28, 52, 34),

    VCP("TALKBOX FNK", 100,  0,  0, 55, VOCO_SRC_AUTO, VOCO_PHR_DAFT,   58,   2, 82, 12, 48,  0,
        VOCO_CAR_BUZZ,  18, 18, 92,  0, 18, 48, 14, 24, 22, 2,
        VOCO_ENS_OFF, 10, 38, 18, 38, 22),

    VCP("GIANT BASS",  100, 10,  0, 10, VOCO_SRC_AUTO, VOCO_PHR_ROBOT,  38,  -7, 64, 30, 38,  0,
        VOCO_CAR_SUPER, 78, 28, 66,  6, 38, 36,  6, 46,  0, 0,
        VOCO_ENS_I,  14, 54, 42, 70, 52),

    VCP("ANGEL SOPRN", 94, 34, 16, 92, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   42,  +7, 62, 42, 44,  0,
        VOCO_CAR_PWM,    0, 30, 80, 24, 58, 42, 10, 50,  0, 0,
        VOCO_ENS_II, 26, 60, 56, 82, 78),

    VCP("WHISPER VOX", 96, 16,  0, 62, VOCO_SRC_AUTO, VOCO_PHR_WHISPER, 46,  +2, 54, 34, 92,  0,
        VOCO_CAR_PWM,   10, 26, 76, 16, 48, 40,  8, 46,  0, 0,
        VOCO_ENS_II, 28, 58, 54, 80, 74),

    VCP("BEAT VOCO",   100,  0,  0, 50, VOCO_SRC_AUTO, VOCO_PHR_BEAT,   66,   0, 70,  8, 74,  0,
        VOCO_CAR_SUPER, 48, 26, 88,  0, 18, 40,  0, 40,  0, 0,
        VOCO_ENS_I,  22, 44, 24, 48, 62),

    VCP("CYLON METAL", 100,  0,  0, 45, VOCO_SRC_AUTO, VOCO_PHR_ROBOT,  54,  +4, 92, 16, 62,  0,
        VOCO_CAR_BUZZ,  28, 46, 94,  0, 26, 56, 18, 12,  0, 0,
        VOCO_ENS_I,  26, 36, 34, 58, 56),

    VCP("CRISP SPECH", 100,  0,  0, 52, VOCO_SRC_USB,  VOCO_PHR_VOWELS, 50,   0, 72, 10, 82, 12,
        VOCO_CAR_BUZZ,  18, 14, 92,  0, 20, 40,  0, 40,  0, 0,
        VOCO_ENS_OFF,  0, 44, 16, 38, 28),

    VCP("SUB ROBOT",   100,  0,  0, 20, VOCO_SRC_AUTO, VOCO_PHR_DAFT,   56,  -5, 68, 16, 50,  0,
        VOCO_CAR_SAW,   92, 20, 74,  0, 22, 40,  0, 40, 14, 2,
        VOCO_ENS_OFF, 12, 46, 20, 44, 24),

    VCP("USB LIVE FX", 96,  0,  0, 50, VOCO_SRC_USB,  VOCO_PHR_VOWELS, 50,   0, 64, 18, 72, 16,
        VOCO_CAR_SUPER, 26, 24, 84,  4, 28, 42,  6, 40,  0, 0,
        VOCO_ENS_I,  18, 50, 32, 58, 58),

    /* ============ P12 - P21: VP-330 HUMAN VOICE CHOIRS & STRINGS ============ */
    VCP("VP HUMAN VX",  0, 96, 18, 54, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   40,   0, 56, 32, 30,  0,
        VOCO_CAR_SUPER, 24, 34, 72, 32, 56, 42, 10, 52,  0, 0,
        VOCO_ENS_II, 16, 56, 52, 78, 76),

    VCP("MALE CHOIR",   0, 100,  0, 14, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,  36,  -3, 54, 36, 20,  0,
        VOCO_CAR_SAW,   56, 32, 62, 36, 58, 38, 10, 56,  0, 0,
        VOCO_ENS_II, 12, 58, 56, 84, 72),

    VCP("FEMALE 4'",    0, 100, 12, 90, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,  42,  +4, 58, 36, 28,  0,
        VOCO_CAR_PWM,    0, 30, 82, 30, 60, 44, 12, 50,  0, 0,
        VOCO_ENS_II, 20, 60, 58, 84, 80),

    VCP("VANGELIS VX", 26, 92, 38, 62, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   32,  +2, 56, 48, 30,  0,
        VOCO_CAR_SUPER, 34, 40, 74, 44, 68, 38, 12, 58,  0, 0,
        VOCO_ENS_II, 26, 66, 66, 90, 86),

    VCP("VP STRINGS",   0,  0, 100, 50, VOCO_SRC_AUTO, VOCO_PHR_VOWELS, 40,   0, 52, 30, 20,  0,
        VOCO_CAR_SUPER, 20, 32, 80, 34, 58, 44, 10, 52,  0, 0,
        VOCO_ENS_II, 14, 54, 48, 76, 80),

    VCP("STRNG + VOX",  0, 76, 78, 58, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   40,   0, 54, 34, 24,  0,
        VOCO_CAR_SUPER, 24, 36, 76, 36, 62, 42, 10, 54,  0, 0,
        VOCO_ENS_II, 18, 58, 54, 80, 82),

    VCP("BLADE CHOIR", 34, 88, 42, 42, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   28,  -2, 58, 56, 26,  0,
        VOCO_CAR_SUPER, 48, 44, 70, 52, 74, 36, 12, 60,  0, 0,
        VOCO_ENS_II, 30, 70, 70, 92, 88),

    VCP("DARK MONKS",  22, 96, 20,  8, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   26,  -6, 56, 52, 18,  0,
        VOCO_CAR_SAW,   76, 38, 58, 48, 72, 32,  8, 62,  0, 0,
        VOCO_ENS_II, 20, 68, 72, 94, 82),

    VCP("SOLINA VP",    0, 22, 96, 68, VOCO_SRC_AUTO, VOCO_PHR_VOWELS,  38,   0, 50, 30, 20,  0,
        VOCO_CAR_SUPER, 16, 36, 84, 28, 56, 46, 10, 48,  0, 0,
        VOCO_ENS_II, 16, 56, 50, 76, 84),

    VCP("SPACE CHOIR", 44, 82, 34, 76, VOCO_SRC_AUTO, VOCO_PHR_VOWELS,  30,  +5, 64, 58, 42,  0,
        VOCO_CAR_PWM,   24, 42, 78, 46, 76, 34, 12, 56,  0, 0,
        VOCO_ENS_II, 36, 72, 68, 92, 90),

    /* ============ P22 - P31: HYBRID VOCODER + STUDIO PATCHES ============ */
    VCP("CYBER CHOIR", 86, 54, 22, 64, VOCO_SRC_AUTO, VOCO_PHR_VOWELS,  48,  +2, 68, 28, 58,  0,
        VOCO_CAR_SUPER, 32, 34, 84, 14, 46, 44, 10, 44,  0, 0,
        VOCO_ENS_II, 24, 54, 48, 76, 76),

    VCP("GLASS VOCO",  92, 24, 26, 88, VOCO_SRC_AUTO, VOCO_PHR_VOWELS,  44,  +6, 82, 38, 66,  0,
        VOCO_CAR_PWM,    0, 26, 92, 12, 54, 46,  8, 42,  0, 0,
        VOCO_ENS_II, 32, 62, 56, 82, 78),

    VCP("ACID VOCO",   100,  0,  0, 50, VOCO_SRC_AUTO, VOCO_PHR_BEAT,   72,  +3, 88, 10, 58,  0,
        VOCO_CAR_BUZZ,  44, 18, 96,  0, 16, 40,  0, 40, 26, 2,
        VOCO_ENS_OFF, 28, 40, 22, 46, 38),

    VCP("WIND TALKER", 88, 34, 18, 60, VOCO_SRC_AUTO, VOCO_PHR_WHISPER, 34,  +1, 60, 52, 96,  0,
        VOCO_CAR_SUPER, 20, 40, 74, 42, 70, 34, 10, 52,  0, 0,
        VOCO_ENS_II, 34, 68, 66, 90, 86),

    VCP("ORGAN VOCO",  84, 38, 14, 44, VOCO_SRC_AUTO, VOCO_PHR_ROBOT,   48,   0, 62, 24, 44,  0,
        VOCO_CAR_PWM,   64, 18, 76,  4, 26, 56, 12, 28,  0, 0,
        VOCO_ENS_I,  14, 46, 44, 72, 58),

    VCP("BRASS VOCO",  86, 16, 42, 38, VOCO_SRC_AUTO, VOCO_PHR_DAFT,    52,  -2, 62, 22, 46,  0,
        VOCO_CAR_SUPER, 28, 34, 82, 12, 34, 42,  8, 44,  0, 0,
        VOCO_ENS_I,  16, 48, 38, 64, 66),

    VCP("ECHO TALK",   96, 14,  0, 56, VOCO_SRC_AUTO, VOCO_PHR_DAFT,    54,   0, 70, 18, 64,  0,
        VOCO_CAR_BUZZ,  22, 22, 86,  4, 28, 44,  6, 42,  0, 0,
        VOCO_ENS_I,  48, 56, 42, 70, 72),

    VCP("SHIMMER VOX", 74, 62, 46, 84, VOCO_SRC_AUTO, VOCO_PHR_CHOIR,   36,  +8, 66, 54, 48,  0,
        VOCO_CAR_SUPER, 18, 38, 86, 38, 72, 40, 12, 52,  0, 0,
        VOCO_ENS_II, 34, 66, 66, 90, 88),

    VCP("RADIO VOICE", 100,  0,  0, 50, VOCO_SRC_AUTO, VOCO_PHR_ROBOT,  58,  +1, 90, 12, 84, 10,
        VOCO_CAR_BUZZ,   0,  8, 96,  0, 18, 40,  0, 40,  0, 0,
        VOCO_ENS_OFF, 14, 34, 18, 40, 20),

    VCP("INIT VOCO",   100,  0,  0, 50, VOCO_SRC_AUTO, VOCO_PHR_VOWELS, 48,   0, 62, 20, 56,  0,
        VOCO_CAR_SAW,   20, 20, 80,  4, 26, 42,  0, 42,  0, 0,
        VOCO_ENS_I,   0, 48, 24, 52, 48)
};

#undef VCP
