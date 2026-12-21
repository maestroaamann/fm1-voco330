/* SPDX-License-Identifier: MPL-2.0 */
/* VOCO-330 DSP engine:
 *   - Real-time 16-Band Analog-Style Vocoder (USB Audio In via plat_usb_audio_in()
 *     + built-in standalone talking vowel / beat modulator in AUTO or INT mode)
 *   - Formant Shift (-12..+12 semitones), Bandwidth Q, Env Release, Sibilance, Spectrum Freeze
 *   - Roland VP-330 6-voice Carrier + Human Voice Choir (Male 8' <-> Female 4') + Strings
 *   - Dual-LFO 3-Phase VP-330 BBD Ensemble Chorus + Stereo Delay + Velvet Hall Reverb
 *
 * Compiled at -O2 (fm1.toml: o2 = ["dsp/voco_dsp.c"]).
 * Hot per-sample inner loop runs from SRAM (PLAT_RAM_CODE) with zero XIP calls.
 * Single-precision float only; no doubles, no libm, no 64-bit divisions. */

#include <stdint.h>
#include "plat.h"
#include "fastmath.h"
#include "voco_dsp.h"

#define VC_SR       44117.6f
#define VC_INV_SR   (1.0f / VC_SR)

#define ENS_LEN     2048u
#define ENS_MASK    (ENS_LEN - 1u)
#define DLY_LEN     16384u
#define DLY_MASK    (DLY_LEN - 1u)

/* Compact Velvet Hall Reverb (~26 KB float) */
#define RV_AP1 137u
#define RV_AP2 101u
#define RV_AP3 313u
#define RV_AP4 233u
#define RV_LA1 547u
#define RV_LD1 1249u
#define RV_LA2 653u
#define RV_LD2 991u
#define RV_RA1 577u
#define RV_RD1 1181u
#define RV_RA2 701u
#define RV_RD2 929u

static float   ens_l[ENS_LEN] PLAT_POOL;
static float   ens_r[ENS_LEN] PLAT_POOL;
static int16_t dly_l[DLY_LEN] PLAT_POOL;
static int16_t dly_r[DLY_LEN] PLAT_POOL;

static float rv_ap1[RV_AP1] PLAT_POOL;
static float rv_ap2[RV_AP2] PLAT_POOL;
static float rv_ap3[RV_AP3] PLAT_POOL;
static float rv_ap4[RV_AP4] PLAT_POOL;
static float rv_la1[RV_LA1] PLAT_POOL;
static float rv_ld1[RV_LD1] PLAT_POOL;
static float rv_la2[RV_LA2] PLAT_POOL;
static float rv_ld2[RV_LD2] PLAT_POOL;
static float rv_ra1[RV_RA1] PLAT_POOL;
static float rv_rd1[RV_RD1] PLAT_POOL;
static float rv_ra2[RV_RA2] PLAT_POOL;
static float rv_rd2[RV_RD2] PLAT_POOL;

/* 16 logarithmic vocoder band center frequencies (110 Hz .. 7600 Hz) */
static const float BAND_HZ[VOCO_BANDS] = {
    110.0f,  146.0f,  194.0f,  258.0f,
    343.0f,  456.0f,  606.0f,  806.0f,
    1072.0f, 1425.0f, 1895.0f, 2520.0f,
    3350.0f, 4455.0f, 5920.0f, 7600.0f
};

/* Speech vowel formant frequencies (F1, F2, F3) for standalone internal modulator */
static const float VOWEL_F[6][3] = {
    { 730.0f, 1090.0f, 2440.0f },       /* AH */
    { 530.0f, 1840.0f, 2480.0f },       /* EH */
    { 270.0f, 2290.0f, 3010.0f },       /* EE */
    { 570.0f,  840.0f, 2410.0f },       /* OH */
    { 300.0f,  870.0f, 2240.0f },       /* OO */
    { 440.0f, 1520.0f, 2600.0f }        /* UH */
};

typedef struct {
    int32_t  note;
    uint32_t age;
    uint8_t  active;
    uint8_t  gate;
    uint8_t  held;
    uint8_t  vel;
    uint8_t  prs;
    float    vel_f;
    float    pitch_cur;
    float    pitch_tgt;
    float    ph1;
    float    ph2;
    float    ph_sub;
    float    env;
    float    vib_env;
    float    inc1;
    float    inc2;
    float    inc_sub;
    float    amp_scale;
    float    pan_l, pan_r;
} voco_voice_t;

typedef struct {
    /* 16-band Analysis SVFs + Envelope Followers + 16-band Synthesis SVFs */
    float ana_ic1[VOCO_BANDS], ana_ic2[VOCO_BANDS];
    float syn_ic1[VOCO_BANDS], syn_ic2[VOCO_BANDS];
    float env[VOCO_BANDS];
    float sib_lp, sib_env;
    /* Internal standalone speech/beat modulator state */
    float int_ph, int_sub_ph, int_amp;
    float int_f1a, int_f1b, int_f2a, int_f2b, int_f3a, int_f3b;
    /* VP-330 Human Voice 3-formant choir bank (stereo L/R) */
    float ch_f1l1, ch_f1l2, ch_f2l1, ch_f2l2, ch_f3l1, ch_f3l2;
    float ch_f1r1, ch_f1r2, ch_f2r1, ch_f2r2, ch_f3r1, ch_f3r2;
    /* VP-330 Strings body filter */
    float str_lp_l, str_lp_r;
    /* VP-330 3-Phase BBD Ensemble Chorus */
    uint32_t ens_wr;
    float    ens_ph_lo, ens_ph_hi;
    float    ens_lp_l, ens_lp_r;
    /* Stereo Delay */
    uint32_t dly_wr;
    float    dly_lp_l, dly_lp_r;
    float    dly_time_sm;
    /* Velvet Hall Reverb */
    uint32_t p_ap1, p_ap2, p_ap3, p_ap4;
    uint32_t p_la1, p_ld1, p_la2, p_ld2;
    uint32_t p_ra1, p_rd1, p_ra2, p_rd2;
    float    rv_lp_l, rv_lp_r;
    float    rv_tank_l, rv_tank_r;
    float    rv_lfo;
    /* Master stereo DC blocker */
    float    dc_xl, dc_yl, dc_xr, dc_yr;
} voco_fx_t;

typedef struct {
    uint32_t n;
    const int32_t *usb_in;
    uint8_t  use_usb;
    uint8_t  frozen;
    uint8_t  car_wave;
    uint8_t  ensemble;
    float    voco_lvl, choir_lvl, str_lvl;
    float    sub_lvl, dry_mod, sib_amt, car_bright;
    float    pw;
    float    amp_atk, amp_rel;
    float    env_atk, env_rel;
    float    band_k;
    float    g_ana[VOCO_BANDS];
    float    g_syn[VOCO_BANDS];
    /* Internal modulator block targets */
    float    int_inc, int_gain, int_nz;
    float    int_g1, int_g2, int_g3;
    /* VP-330 Choir formant coeffs */
    float    ch_g1, ch_g2, ch_g3;
    /* FX */
    float    ens_inc_lo, ens_inc_hi, ens_dep_lo, ens_dep_hi, ens_wet;
    float    dly_tgt, dly_fb, dly_mix;
    float    rev_decay, rev_mix;
    float    master_tgt;
} voco_block_t;

static const float VOICE_PAN[VOCO_VOICES] = { -0.78f, 0.78f, -0.46f, 0.46f, -0.18f, 0.18f };
static const float UNI3_DET[3]            = { -0.22f, 0.0f, 0.22f };

static voco_preset_t cur_p;
static voco_voice_t  voices[VOCO_VOICES];
static voco_fx_t     fx;
static uint32_t      voice_clock = 1u;
static uint32_t      rng_state = 0x19790330u;
static float         gain_now = 0.0f;
static float         vib_ph = 0.0f;
static float         pwm_ph = 0.0f;
static float         phr_ph = 0.0f;
static float         usb_activity = 0.0f;
static float         mod_peak_sm = 0.0f;
static uint8_t       frozen = 0u;

static float         ctrl_bend = 0.0f;
static float         ctrl_mod = 0.0f;
static float         ctrl_cprs = 0.0f;
static uint8_t       ctrl_sustain = 0u;
static uint8_t       cfg_bend_range = 2u;
static uint8_t       cfg_vel_curve = 1u;
static uint8_t       cfg_prs_dest = 1u;
static int32_t       mono_last_note = -1;

static volatile uint8_t demo_on = 0u;
static uint32_t demo_samples = 0u;
static uint32_t demo_step = 0u;
static int8_t   demo_held[4] = { -1, -1, -1, -1 };

static voco_meter_t meter;

/* ----------------------------------------------------- inline SRAM helpers --- */

static inline __attribute__((always_inline)) float vc_tanh(float x)
{
    float x2;
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static inline __attribute__((always_inline)) float vc_sin01(float ph)
{
    float x = ph - (float)((int32_t)ph);
    float t, y;
    if (x < 0.0f) x += 1.0f;
    t = x * 2.0f - 1.0f;
    y = 4.0f * t * (1.0f - (t < 0.0f ? -t : t));
    return 0.225f * (y * (y < 0.0f ? -y : y) - y) + y;
}

static inline __attribute__((always_inline)) float vc_rand(uint32_t *st)
{
    uint32_t s = *st;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    *st = s;
    return (float)((int32_t)s) * (1.0f / 2147483648.0f);
}

static inline __attribute__((always_inline)) float vc_read_ring(const float *buf, uint32_t mask,
                                                                uint32_t wr, float delay)
{
    int32_t di = (int32_t)delay;
    float frac = delay - (float)di;
    uint32_t i0 = (wr - (uint32_t)di) & mask;
    uint32_t i1 = (i0 - 1u) & mask;
    return buf[i0] + (buf[i1] - buf[i0]) * frac;
}

/* TPT State Variable Band-Pass Filter */
static inline __attribute__((always_inline)) float vc_bp(float x, float g, float k,
                                                         float *ic1, float *ic2)
{
    float v3 = x - *ic2;
    float a1 = 1.0f / (1.0f + g * (g + k));
    float v1 = a1 * (*ic1 + g * v3);
    float v2 = *ic2 + g * v1;
    *ic1 = 2.0f * v1 - *ic1;
    *ic2 = 2.0f * v2 - *ic2;
    return v1;
}

static inline __attribute__((always_inline)) float vc_rv_ap(float *buf, uint32_t len, uint32_t *pos,
                                                            float x, float g)
{
    uint32_t p = *pos;
    float d = buf[p];
    float v = x - g * d;
    buf[p] = v;
    if (++p >= len) p = 0u;
    *pos = p;
    return d + g * v;
}

/* ----------------------------------------------------- SRAM hot render loop --- */

static PLAT_RAM_CODE __attribute__((noinline)) void voco_dsp_loop(int32_t *lr, const voco_block_t *b)
{
    uint32_t i, v, k;
    uint32_t n = b->n;
    uint32_t rng = rng_state;
    float gnow = gain_now;
    float gtgt = b->master_tgt;
    float pw = b->pw;
    float peak = 0.0f;

    for (i = 0; i < n; i++) {
        float mod_s, nz = vc_rand(&rng);
        float car_m = 0.0f, str_l = 0.0f, str_r = 0.0f, ch_l = 0.0f, ch_r = 0.0f;
        float voc_out = 0.0f, mix_l, mix_r;

        /* ========== 1. MODULATOR SIGNAL (LIVE USB AUDIO IN OR BUILT-IN TALKING PHRASE) ========== */
        if (b->use_usb && b->usb_in) {
            float ul = (float)b->usb_in[2u * i] * (1.0f / 8388608.0f);
            float ur = (float)b->usb_in[2u * i + 1u] * (1.0f / 8388608.0f);
            mod_s = (ul + ur) * 0.85f;
        } else {
            /* Built-in standalone talking vowel / robotic / beat modulator! */
            float iph = fx.int_ph + b->int_inc;
            float excite, f1, f2, f3;
            if (iph >= 1.0f) iph -= 1.0f;
            fx.int_ph = iph;
            /* Glottal buzz pulse + consonant breath noise */
            excite = ((2.0f * iph - 1.0f) * (1.0f - b->int_nz) + nz * b->int_nz) * b->int_gain;
            f1 = vc_bp(excite, b->int_g1, 0.24f, &fx.int_f1a, &fx.int_f1b);
            f2 = vc_bp(excite, b->int_g2, 0.24f, &fx.int_f2a, &fx.int_f2b);
            f3 = vc_bp(excite, b->int_g3, 0.28f, &fx.int_f3a, &fx.int_f3b);
            mod_s = (f1 * 0.65f + f2 * 0.55f + f3 * 0.40f + nz * b->int_nz * b->int_gain * 0.45f);
        }
        {
            float am = mod_s < 0.0f ? -mod_s : mod_s;
            if (am > peak) peak = am;
        }

        /* High-pass consonant / sibilance detector */
        fx.sib_lp += (mod_s - fx.sib_lp) * 0.42f;
        {
            float hp = mod_s - fx.sib_lp;
            float ah = hp < 0.0f ? -hp : hp;
            fx.sib_env += (ah - fx.sib_env) * (ah > fx.sib_env ? 0.08f : 0.002f);
        }

        /* ========== 2. 6-VOICE VP-330 CARRIER + CHOIR + STRINGS SYNTH ========== */
        for (v = 0; v < VOCO_VOICES; v++) {
            voco_voice_t *vc = &voices[v];
            float env, ph1, ph2, phs, o1, o2, sub, sig;
            if (!vc->active) continue;

            env = vc->env;
            if (vc->gate) {
                env += (1.0f - env) * b->amp_atk;
            } else {
                env -= env * b->amp_rel;
                if (env < 0.0003f) { vc->env = 0.0f; vc->active = 0u; continue; }
            }
            vc->env = env;

            ph1 = vc->ph1 + vc->inc1;
            if (ph1 >= 1.0f) ph1 -= 1.0f;
            vc->ph1 = ph1;

            ph2 = vc->ph2 + vc->inc2;
            if (ph2 >= 1.0f) ph2 -= 1.0f;
            vc->ph2 = ph2;

            phs = vc->ph_sub + vc->inc_sub;
            if (phs >= 1.0f) phs -= 1.0f;
            vc->ph_sub = phs;

            o1 = 2.0f * ph1 - 1.0f;
            if (b->car_wave == VOCO_CAR_PWM) {
                o2 = (ph2 < pw) ? 1.0f : -1.0f;
                sig = o2 * 0.72f + o1 * 0.28f;
            } else if (b->car_wave == VOCO_CAR_SUPER) {
                o2 = 2.0f * ph2 - 1.0f;
                sig = (o1 + o2) * 0.58f;
            } else if (b->car_wave == VOCO_CAR_BUZZ) {
                /* Classic bright nasal vocoder carrier (narrow pulse + saw) */
                o2 = (ph1 < 0.16f) ? 1.3f : -0.35f;
                sig = o2 * 0.65f + (2.0f * ph2 - 1.0f) * 0.42f;
            } else {
                sig = o1 * 0.75f + (2.0f * ph2 - 1.0f) * 0.30f;
            }

            sub = (phs < 0.5f) ? 1.0f : -1.0f;
            sig = (sig + sub * b->sub_lvl * 0.65f) * env * vc->amp_scale;

            car_m += sig;
            str_l += o1 * env * vc->amp_scale * vc->pan_l;
            str_r += (2.0f * ph2 - 1.0f) * env * vc->amp_scale * vc->pan_r;
            ch_l  += sig * vc->pan_l;
            ch_r  += sig * vc->pan_r;
        }

        /* ========== 3. REAL-TIME 16-BAND ANALYSIS & SYNTHESIS VOCODER ========== */
        if (b->voco_lvl > 0.002f) {
            float car_in = car_m * (0.75f + b->car_bright * 0.45f) + nz * fx.sib_env * b->sib_amt * 2.2f;
            float sum = 0.0f;
            for (k = 0; k < VOCO_BANDS; k++) {
                float e = fx.env[k];
                if (!b->frozen) {
                    float ab = vc_bp(mod_s, b->g_ana[k], b->band_k, &fx.ana_ic1[k], &fx.ana_ic2[k]);
                    float a = ab < 0.0f ? -ab : ab;
                    e += (a - e) * (a > e ? b->env_atk : b->env_rel);
                    fx.env[k] = e;
                }
                {
                    float sb = vc_bp(car_in, b->g_syn[k], b->band_k, &fx.syn_ic1[k], &fx.syn_ic2[k]);
                    sum += sb * e;
                }
            }
            voc_out = vc_tanh(sum * 2.4f) * b->voco_lvl;
        } else if (!b->frozen) {
            /* Still track live 16-band meter even if vocoder fader is down */
            for (k = 0; k < VOCO_BANDS; k++) {
                float ab = vc_bp(mod_s, b->g_ana[k], b->band_k, &fx.ana_ic1[k], &fx.ana_ic2[k]);
                float a = ab < 0.0f ? -ab : ab;
                fx.env[k] += (a - fx.env[k]) * (a > fx.env[k] ? b->env_atk : b->env_rel);
            }
        }

        /* ========== 4. VP-330 HUMAN VOICE CHOIR + STRINGS SECTION ========== */
        mix_l = voc_out + mod_s * b->dry_mod * 0.40f;
        mix_r = voc_out + mod_s * b->dry_mod * 0.40f;

        if (b->choir_lvl > 0.002f) {
            float cl = vc_bp(ch_l, b->ch_g1, 0.28f, &fx.ch_f1l1, &fx.ch_f1l2) * 0.62f
                     + vc_bp(ch_l, b->ch_g2, 0.28f, &fx.ch_f2l1, &fx.ch_f2l2) * 0.56f
                     + vc_bp(ch_l, b->ch_g3, 0.34f, &fx.ch_f3l1, &fx.ch_f3l2) * 0.42f;
            float cr = vc_bp(ch_r, b->ch_g1, 0.28f, &fx.ch_f1r1, &fx.ch_f1r2) * 0.62f
                     + vc_bp(ch_r, b->ch_g2, 0.28f, &fx.ch_f2r1, &fx.ch_f2r2) * 0.56f
                     + vc_bp(ch_r, b->ch_g3, 0.34f, &fx.ch_f3r1, &fx.ch_f3r2) * 0.42f;
            mix_l += cl * b->choir_lvl * 1.15f;
            mix_r += cr * b->choir_lvl * 1.15f;
        }

        if (b->str_lvl > 0.002f) {
            fx.str_lp_l += (str_l - fx.str_lp_l) * 0.45f;
            fx.str_lp_r += (str_r - fx.str_lp_r) * 0.45f;
            mix_l += fx.str_lp_l * b->str_lvl * 0.65f;
            mix_r += fx.str_lp_r * b->str_lvl * 0.65f;
        }

        /* ========== 5. VP-330 3-PHASE BBD ENSEMBLE CHORUS ========== */
        {
            uint32_t wr = fx.ens_wr;
            ens_l[wr] = mix_l;
            ens_r[wr] = mix_r;
            if (b->ensemble != VOCO_ENS_OFF) {
                float plo = fx.ens_ph_lo + b->ens_inc_lo;
                float phi = fx.ens_ph_hi + b->ens_inc_hi;
                float d1, d2, d3, t1, t2, t3;
                if (plo >= 1.0f) plo -= 1.0f;
                if (phi >= 1.0f) phi -= 1.0f;
                fx.ens_ph_lo = plo;
                fx.ens_ph_hi = phi;

                d1 = 280.0f + vc_sin01(plo) * b->ens_dep_lo + vc_sin01(phi) * b->ens_dep_hi;
                d2 = 340.0f + vc_sin01(plo + 0.3333f) * b->ens_dep_lo + vc_sin01(phi + 0.3333f) * b->ens_dep_hi;
                d3 = 400.0f + vc_sin01(plo + 0.6667f) * b->ens_dep_lo + vc_sin01(phi + 0.6667f) * b->ens_dep_hi;

                t1 = vc_read_ring(ens_l, ENS_MASK, wr, d1);
                t2 = 0.5f * (vc_read_ring(ens_l, ENS_MASK, wr, d2) + vc_read_ring(ens_r, ENS_MASK, wr, d2));
                t3 = vc_read_ring(ens_r, ENS_MASK, wr, d3);

                fx.ens_lp_l += ((t1 * 0.58f + t2 * 0.48f) - fx.ens_lp_l) * 0.44f;
                fx.ens_lp_r += ((t3 * 0.58f + t2 * 0.48f) - fx.ens_lp_r) * 0.44f;

                mix_l = mix_l * (1.0f - b->ens_wet * 0.45f) + fx.ens_lp_l * b->ens_wet;
                mix_r = mix_r * (1.0f - b->ens_wet * 0.45f) + fx.ens_lp_r * b->ens_wet;
            }
            fx.ens_wr = (wr + 1u) & ENS_MASK;
        }

        /* ========== 6. STEREO PING-PONG DELAY ========== */
        if (b->dly_mix > 0.002f) {
            uint32_t wr = fx.dly_wr;
            uint32_t dt_l, dt_r;
            float tap_l, tap_r;
            fx.dly_time_sm += (b->dly_tgt - fx.dly_time_sm) * 0.0012f;
            dt_l = (uint32_t)fx.dly_time_sm;
            dt_r = (dt_l * 3u) >> 2;
            if (dt_l < 64u) dt_l = 64u;
            if (dt_l > DLY_LEN - 64u) dt_l = DLY_LEN - 64u;
            if (dt_r < 48u) dt_r = 48u;

            tap_l = (float)dly_l[(wr - dt_l) & DLY_MASK] * (1.0f / 20000.0f);
            tap_r = (float)dly_r[(wr - dt_r) & DLY_MASK] * (1.0f / 20000.0f);
            fx.dly_lp_l += (tap_l - fx.dly_lp_l) * 0.36f;
            fx.dly_lp_r += (tap_r - fx.dly_lp_r) * 0.36f;

            dly_l[wr] = (int16_t)(vc_tanh(mix_l * 0.65f + fx.dly_lp_r * b->dly_fb) * 20000.0f);
            dly_r[wr] = (int16_t)(vc_tanh(mix_r * 0.65f + fx.dly_lp_l * b->dly_fb) * 20000.0f);
            fx.dly_wr = (wr + 1u) & DLY_MASK;

            mix_l += fx.dly_lp_l * b->dly_mix;
            mix_r += fx.dly_lp_r * b->dly_mix;
        }

        /* ========== 7. VELVET HALL REVERB ========== */
        if (b->rev_mix > 0.002f) {
            float mono = (mix_l + mix_r) * 0.34f;
            float diff, mod_s, tl, tr, rl, rr;

            diff = vc_rv_ap(rv_ap1, RV_AP1, &fx.p_ap1, mono, 0.72f);
            diff = vc_rv_ap(rv_ap2, RV_AP2, &fx.p_ap2, diff, 0.72f);
            diff = vc_rv_ap(rv_ap3, RV_AP3, &fx.p_ap3, diff, 0.60f);
            diff = vc_rv_ap(rv_ap4, RV_AP4, &fx.p_ap4, diff, 0.60f);

            fx.rv_lfo += 0.62f * VC_INV_SR;
            if (fx.rv_lfo >= 1.0f) fx.rv_lfo -= 1.0f;
            mod_s = vc_sin01(fx.rv_lfo) * 9.0f;

            {
                float x = diff + fx.rv_tank_r * b->rev_decay;
                uint32_t p = fx.p_la1;
                uint32_t rp = p + RV_LA1 - (uint32_t)(12 + (int32_t)mod_s);
                if (rp >= RV_LA1) rp -= RV_LA1;
                float d = rv_la1[rp];
                float v1 = x + 0.62f * d;
                float y1 = d - 0.62f * v1;
                rv_la1[p] = v1;
                if (++p >= RV_LA1) p = 0u;
                fx.p_la1 = p;

                p = fx.p_ld1; d = rv_ld1[p]; rv_ld1[p] = y1;
                if (++p >= RV_LD1) p = 0u;
                fx.p_ld1 = p;

                fx.rv_lp_l += (d - fx.rv_lp_l) * 0.46f;
                y1 = vc_rv_ap(rv_la2, RV_LA2, &fx.p_la2, fx.rv_lp_l * b->rev_decay, 0.48f);

                p = fx.p_ld2; tl = rv_ld2[p]; rv_ld2[p] = y1;
                if (++p >= RV_LD2) p = 0u;
                fx.p_ld2 = p;
                fx.rv_tank_l = tl;
            }
            {
                float x = diff + fx.rv_tank_l * b->rev_decay;
                uint32_t p = fx.p_ra1;
                uint32_t rp = p + RV_RA1 - (uint32_t)(12 - (int32_t)mod_s);
                if (rp >= RV_RA1) rp -= RV_RA1;
                float d = rv_ra1[rp];
                float v1 = x + 0.62f * d;
                float y1 = d - 0.62f * v1;
                rv_ra1[p] = v1;
                if (++p >= RV_RA1) p = 0u;
                fx.p_ra1 = p;

                p = fx.p_rd1; d = rv_rd1[p]; rv_rd1[p] = y1;
                if (++p >= RV_RD1) p = 0u;
                fx.p_rd1 = p;

                fx.rv_lp_r += (d - fx.rv_lp_r) * 0.46f;
                y1 = vc_rv_ap(rv_ra2, RV_RA2, &fx.p_ra2, fx.rv_lp_r * b->rev_decay, 0.48f);

                p = fx.p_rd2; tr = rv_rd2[p]; rv_rd2[p] = y1;
                if (++p >= RV_RD2) p = 0u;
                fx.p_rd2 = p;
                fx.rv_tank_r = tr;
            }

            rl = fx.rv_lp_l * 0.56f + tr * 0.44f - fx.rv_lp_r * 0.20f;
            rr = fx.rv_lp_r * 0.56f + tl * 0.44f - fx.rv_lp_l * 0.20f;
            mix_l = mix_l * (1.0f - b->rev_mix * 0.30f) + rl * b->rev_mix * 1.10f;
            mix_r = mix_r * (1.0f - b->rev_mix * 0.30f) + rr * b->rev_mix * 1.10f;
        }

        /* Master stereo DC blocker */
        {
            float yl = mix_l - fx.dc_xl + 0.9985f * fx.dc_yl;
            float yr = mix_r - fx.dc_xr + 0.9985f * fx.dc_yr;
            fx.dc_xl = mix_l; fx.dc_yl = yl;
            fx.dc_xr = mix_r; fx.dc_yr = yr;
            mix_l = yl; mix_r = yr;
        }

        gnow += (gtgt - gnow) * 0.004f;
        mix_l = vc_tanh(mix_l * 0.85f) * gnow;
        mix_r = vc_tanh(mix_r * 0.85f) * gnow;

        lr[2u * i]      = (int32_t)mix_l;
        lr[2u * i + 1u] = (int32_t)mix_r;
    }

    rng_state = rng;
    gain_now = gnow;
    mod_peak_sm = peak;
}

/* ----------------------------------------------------- control-rate helpers --- */

static float vc_env_c(uint8_t val)
{
    float sec = (val == 0u) ? 0.0025f : (0.003f * fm_exp2f((float)val * 0.110f));
    return 1.0f - fm_expf(-1.0f / (sec * VC_SR));
}

static float vc_svf_g(float hz)
{
    float x = 3.14159265f * fm_clampf(hz, 55.0f, 13500.0f) * VC_INV_SR;
    float x2 = x * x;
    return x * (1.0f + x2 * (0.3333f + 0.1333f * x2));
}

static float vc_curve_vel(uint8_t vel)
{
    float v = (float)vel * (1.0f / 127.0f);
    if (cfg_vel_curve == 0u) return fm_sqrtf(v);
    if (cfg_vel_curve == 2u) return v * v;
    return v;
}

static uint32_t vc_find_voice(int32_t note)
{
    uint32_t i, best = 0u, oldest = 0xFFFFFFFFu;
    for (i = 0; i < VOCO_VOICES; i++)
        if (voices[i].active && voices[i].note == note)
            return i;
    for (i = 0; i < VOCO_VOICES; i++)
        if (!voices[i].active)
            return i;
    for (i = 0; i < VOCO_VOICES; i++) {
        if (!voices[i].gate && voices[i].age < oldest) {
            oldest = voices[i].age; best = i;
        }
    }
    if (oldest != 0xFFFFFFFFu) return best;
    for (i = 0; i < VOCO_VOICES; i++) {
        if (voices[i].age < oldest) {
            oldest = voices[i].age; best = i;
        }
    }
    return best;
}

static void vc_trigger_voice(uint32_t idx, int32_t note, uint8_t vel, int legato)
{
    voco_voice_t *vc = &voices[idx];
    vc->note = note;
    vc->age = voice_clock++;
    vc->gate = 1u;
    vc->held = 1u;
    vc->vel = vel ? vel : 1u;
    vc->vel_f = vc_curve_vel(vc->vel);
    vc->prs = 0u;
    vc->pitch_tgt = (float)note;
    if (!vc->active || !legato) {
        vc->pitch_cur = (float)note;
        vc->vib_env = (cur_p.vib_delay == 0u) ? 1.0f : 0.0f;
        if (!vc->active) {
            vc->env = 0.0f;
            vc->ph1 = (float)idx * 0.17f;
            vc->ph2 = (float)idx * 0.31f;
            vc->ph_sub = (float)idx * 0.11f;
        }
    }
    vc->active = 1u;
}

static void vc_demo_release(void)
{
    uint32_t i;
    for (i = 0; i < 4u; i++) {
        if (demo_held[i] >= 0) {
            voco_dsp_note_off(demo_held[i]);
            demo_held[i] = -1;
        }
    }
}

static void vc_demo_step(uint32_t n)
{
    static const int8_t CHORDS[4][4] = {
        { 48, 55, 60, 63 },     /* Cm */
        { 44, 51, 56, 60 },     /* Ab */
        { 46, 53, 58, 62 },     /* Bb */
        { 43, 50, 55, 59 },     /* G */
    };
    const uint32_t step_len = (uint32_t)(VC_SR * 1.35f);
    const uint32_t gate_len = (uint32_t)(VC_SR * 1.18f);
    uint32_t i;
    if (!demo_on) return;

    if (demo_samples == 0u) {
        uint32_t s = demo_step & 3u;
        for (i = 0; i < 4u; i++) {
            demo_held[i] = CHORDS[s][i];
            voco_dsp_note_on(demo_held[i], 102u);
        }
    }
    demo_samples += n;
    if (demo_samples >= gate_len && demo_held[0] >= 0)
        vc_demo_release();
    if (demo_samples >= step_len) {
        demo_samples = 0u;
        demo_step++;
    }
}

/* --------------------------------------------------------------- public API --- */

void voco_dsp_init(void)
{
    uint32_t i;
    for (i = 0; i < VOCO_VOICES; i++) {
        voices[i] = (voco_voice_t){0};
        voices[i].note = -1;
    }
    fx = (voco_fx_t){0};
    fx.dly_time_sm = 7200.0f;
    for (i = 0; i < ENS_LEN; i++) { ens_l[i] = 0.0f; ens_r[i] = 0.0f; }
    for (i = 0; i < DLY_LEN; i++) { dly_l[i] = 0; dly_r[i] = 0; }
    for (i = 0; i < RV_AP1; i++) rv_ap1[i] = 0.0f;
    for (i = 0; i < RV_AP2; i++) rv_ap2[i] = 0.0f;
    for (i = 0; i < RV_AP3; i++) rv_ap3[i] = 0.0f;
    for (i = 0; i < RV_AP4; i++) rv_ap4[i] = 0.0f;
    for (i = 0; i < RV_LA1; i++) rv_la1[i] = 0.0f;
    for (i = 0; i < RV_LD1; i++) rv_ld1[i] = 0.0f;
    for (i = 0; i < RV_LA2; i++) rv_la2[i] = 0.0f;
    for (i = 0; i < RV_LD2; i++) rv_ld2[i] = 0.0f;
    for (i = 0; i < RV_RA1; i++) rv_ra1[i] = 0.0f;
    for (i = 0; i < RV_RD1; i++) rv_rd1[i] = 0.0f;
    for (i = 0; i < RV_RA2; i++) rv_ra2[i] = 0.0f;
    for (i = 0; i < RV_RD2; i++) rv_rd2[i] = 0.0f;
    meter = (voco_meter_t){0};
    frozen = 0u;
    usb_activity = 0.0f;
    gain_now = 0.0f;
}

void voco_dsp_set_preset(const voco_preset_t *p) { cur_p = *p; }

void voco_dsp_set_global(uint8_t bend_range, uint8_t vel_curve, uint8_t prs_dest)
{
    cfg_bend_range = bend_range ? bend_range : 2u;
    cfg_vel_curve = vel_curve;
    cfg_prs_dest = prs_dest;
}

void voco_dsp_set_freeze(int on) { frozen = on ? 1u : 0u; }
int  voco_dsp_frozen(void)       { return (int)frozen; }

void voco_dsp_note_on(int32_t note, uint8_t vel)
{
    uint32_t i;
    if (vel == 0u) { voco_dsp_note_off(note); return; }
    if (cur_p.voice_mode == 2u) {
        int legato = (voices[0].active && voices[0].gate && cur_p.glide > 0u);
        mono_last_note = note;
        vc_trigger_voice(0u, note, vel, legato);
    } else if (cur_p.voice_mode == 1u) {
        for (i = 0; i < 3u; i++)
            vc_trigger_voice(i, note, vel, 0);
    } else {
        vc_trigger_voice(vc_find_voice(note), note, vel, 0);
    }
}

void voco_dsp_note_off(int32_t note)
{
    uint32_t i;
    if (cur_p.voice_mode == 2u) {
        if (note == mono_last_note) {
            voices[0].held = 0u;
            if (!ctrl_sustain) voices[0].gate = 0u;
        }
        return;
    }
    for (i = 0; i < VOCO_VOICES; i++) {
        if (voices[i].active && voices[i].note == note) {
            voices[i].held = 0u;
            if (!ctrl_sustain) voices[i].gate = 0u;
        }
    }
}

void voco_dsp_poly_pressure(int32_t note, uint8_t prs)
{
    uint32_t i;
    for (i = 0; i < VOCO_VOICES; i++)
        if (voices[i].active && voices[i].note == note)
            voices[i].prs = prs;
}

void voco_dsp_channel_pressure(uint8_t prs) { ctrl_cprs = (float)prs * (1.0f / 127.0f); }
void voco_dsp_pitch_bend(int32_t bend14)    { ctrl_bend = fm_clampf((float)bend14 * (1.0f / 8192.0f), -1.0f, 1.0f); }
void voco_dsp_mod_wheel(uint8_t val)        { ctrl_mod = (float)val * (1.0f / 127.0f); }

void voco_dsp_sustain(uint8_t down)
{
    uint32_t i;
    ctrl_sustain = down ? 1u : 0u;
    if (!ctrl_sustain) {
        for (i = 0; i < VOCO_VOICES; i++)
            if (voices[i].active && !voices[i].held) voices[i].gate = 0u;
    }
}

void voco_dsp_all_notes_off(void)
{
    uint32_t i;
    ctrl_sustain = 0u;
    mono_last_note = -1;
    for (i = 0; i < VOCO_VOICES; i++) { voices[i].gate = 0u; voices[i].held = 0u; }
}

void voco_dsp_panic(void)
{
    uint32_t i;
    demo_on = 0u;
    ctrl_sustain = 0u;
    mono_last_note = -1;
    for (i = 0; i < VOCO_VOICES; i++) {
        voices[i].active = 0u; voices[i].gate = 0u; voices[i].held = 0u; voices[i].env = 0.0f;
    }
    gain_now = 0.0f;
}

void voco_dsp_demo_toggle(int on)
{
    if (on && !demo_on) { demo_on = 1u; demo_samples = 0u; demo_step = 0u; }
    else if (!on && demo_on) { demo_on = 0u; vc_demo_release(); }
}

int  voco_dsp_demo_running(void)     { return (int)demo_on; }
void voco_dsp_get_meter(voco_meter_t *m) { *m = meter; }

void voco_dsp_render(int32_t *lr, const int32_t *usb_in, uint32_t n, uint32_t master_q12)
{
    voco_block_t blk;
    float dt_blk = (float)n * VC_INV_SR;
    float vib_hz = 0.50f * fm_exp2f((float)cur_p.vib_rate * 0.052f);
    float vib_val, pwm_val;
    float bend_semi = ctrl_bend * (float)cfg_bend_range;
    float spread_amt = (float)cur_p.spread * 0.01f;
    float det_semi = (float)cur_p.detune * 0.0042f;
    float vib_ramp = (cur_p.vib_delay == 0u) ? 1.0f : (dt_blk / (0.05f + (float)cur_p.vib_delay * 0.022f));
    float glide_c = (cur_p.voice_mode == 0u || cur_p.glide == 0u)
                  ? 1.0f : (1.0f - fm_expf(-dt_blk / (0.008f + (float)cur_p.glide * 0.005f)));
    float shift_ratio;
    uint32_t v, k, active_cnt = 0u;
    int usb_has_sig = 0;

    if (demo_on)
        vc_demo_step(n);

    /* Detect live USB Audio In stream (zero-latency auto switch!) */
    if (usb_in) {
        int32_t pk = 0;
        for (k = 0; k < n; k += 8u) {
            int32_t a = usb_in[2u * k];
            if (a < 0) a = -a;
            if (a > pk) pk = a;
        }
        if (pk > 18000) usb_activity = 1.0f;    /* ~ -53 dBFS threshold */
        else usb_activity *= 0.96f;
        usb_has_sig = (usb_activity > 0.08f) ? 1 : 0;
    } else {
        usb_activity = 0.0f;
    }

    vib_ph += vib_hz * dt_blk;
    if (vib_ph >= 1.0f) vib_ph -= fm_floorf(vib_ph);
    vib_val = fm_sin_turns(vib_ph);

    pwm_ph += 0.38f * dt_blk;
    if (pwm_ph >= 1.0f) pwm_ph -= fm_floorf(pwm_ph);
    pwm_val = fm_sin_turns(pwm_ph);

    for (v = 0; v < VOCO_VOICES; v++) {
        voco_voice_t *vc = &voices[v];
        float prs_f, vib_amt, note_f, f1, f2, pan;
        if (!vc->active) continue;
        active_cnt++;

        vc->pitch_cur += (vc->pitch_tgt - vc->pitch_cur) * glide_c;
        vc->vib_env += vib_ramp;
        if (vc->vib_env > 1.0f) vc->vib_env = 1.0f;

        prs_f = fm_maxf((float)vc->prs * (1.0f / 127.0f), ctrl_cprs);
        vib_amt = ((float)cur_p.vib_depth * 0.011f) * vc->vib_env + ctrl_mod * 0.45f
                + ((cfg_prs_dest == 2u || cfg_prs_dest == 3u) ? prs_f * 0.35f : 0.0f);

        note_f = vc->pitch_cur + bend_semi + vib_val * vib_amt;
        if (cur_p.voice_mode == 1u && v < 3u)
            note_f += UNI3_DET[v] * (0.45f + (float)cur_p.detune * 0.015f);

        f1 = 440.0f * fm_exp2f((note_f - 69.0f) * (1.0f / 12.0f));
        f2 = 440.0f * fm_exp2f((note_f + det_semi - 69.0f) * (1.0f / 12.0f));
        vc->inc1 = fm_clampf(f1 * VC_INV_SR, 0.0001f, 0.44f);
        vc->inc2 = fm_clampf(f2 * VC_INV_SR, 0.0001f, 0.44f);
        vc->inc_sub = vc->inc1 * 0.5f;
        vc->amp_scale = (0.42f + 0.58f * vc->vel_f) * 0.46f;

        pan = VOICE_PAN[v] * spread_amt;
        vc->pan_l = 0.7071f * (1.0f - pan * 0.58f);
        vc->pan_r = 0.7071f * (1.0f + pan * 0.58f);
    }

    /* Standalone internal talking/beat modulator progression */
    {
        float phr_hz = 0.22f * fm_exp2f((float)cur_p.int_rate * 0.048f);
        uint32_t step;
        float frac, f1, f2, f3;
        phr_ph += phr_hz * dt_blk;
        if (phr_ph >= 6.0f) phr_ph -= 6.0f;
        step = (uint32_t)phr_ph;
        if (step >= 6u) step = 5u;
        frac = phr_ph - (float)step;

        if (cur_p.int_phrase == VOCO_PHR_ROBOT) {
            uint32_t s2 = (step + 1u) % 6u;
            f1 = VOWEL_F[step][0]; f2 = VOWEL_F[step][1]; f3 = VOWEL_F[step][2];
            blk.int_inc = 118.0f * VC_INV_SR;
            blk.int_gain = (frac < 0.72f) ? 1.15f : 0.12f;
            blk.int_nz = (frac < 0.10f) ? 0.65f : 0.12f;
            (void)s2;
        } else if (cur_p.int_phrase == VOCO_PHR_DAFT) {
            uint32_t sub = ((uint32_t)(phr_ph * 4.0f)) & 7u;
            uint32_t vi = (step + sub) % 6u;
            float sf = (phr_ph * 4.0f) - fm_floorf(phr_ph * 4.0f);
            f1 = VOWEL_F[vi][0] * 1.12f; f2 = VOWEL_F[vi][1] * 1.08f; f3 = VOWEL_F[vi][2];
            blk.int_inc = (135.0f + (float)(sub & 3u) * 22.0f) * VC_INV_SR;
            blk.int_gain = (sf < 0.55f) ? 1.25f : 0.15f;
            blk.int_nz = (sf < 0.12f) ? 0.78f : 0.14f;
        } else if (cur_p.int_phrase == VOCO_PHR_BEAT) {
            /* Synthesized Breakbeat Modulator (Kick / Hat / Snare / Hat!) */
            uint32_t sub = ((uint32_t)(phr_ph * 4.0f)) & 3u;
            float sf = (phr_ph * 4.0f) - fm_floorf(phr_ph * 4.0f);
            float env = fm_expf(-sf * 6.5f);
            if (sub == 0u) { f1 = 150.0f; f2 = 420.0f; f3 = 1200.0f; blk.int_nz = 0.15f; }
            else if (sub == 2u) { f1 = 380.0f; f2 = 1600.0f; f3 = 4800.0f; blk.int_nz = 0.85f; }
            else { f1 = 900.0f; f2 = 3400.0f; f3 = 6400.0f; blk.int_nz = 0.95f; }
            blk.int_inc = 110.0f * VC_INV_SR;
            blk.int_gain = 1.45f * env;
        } else if (cur_p.int_phrase == VOCO_PHR_WHISPER) {
            uint32_t next = (step + 1u) % 6u;
            f1 = VOWEL_F[step][0] + (VOWEL_F[next][0] - VOWEL_F[step][0]) * frac;
            f2 = VOWEL_F[step][1] + (VOWEL_F[next][1] - VOWEL_F[step][1]) * frac;
            f3 = VOWEL_F[step][2] + (VOWEL_F[next][2] - VOWEL_F[step][2]) * frac;
            blk.int_inc = 140.0f * VC_INV_SR;
            blk.int_gain = 1.25f;
            blk.int_nz = 0.92f;
        } else {
            /* Smooth A-E-I-O-U vocal sweep / Choir swell */
            uint32_t next = (step + 1u) % 6u;
            f1 = VOWEL_F[step][0] + (VOWEL_F[next][0] - VOWEL_F[step][0]) * frac;
            f2 = VOWEL_F[step][1] + (VOWEL_F[next][1] - VOWEL_F[step][1]) * frac;
            f3 = VOWEL_F[step][2] + (VOWEL_F[next][2] - VOWEL_F[step][2]) * frac;
            blk.int_inc = (cur_p.int_phrase == VOCO_PHR_CHOIR ? 165.0f : 128.0f) * VC_INV_SR;
            blk.int_gain = 1.05f;
            blk.int_nz = 0.16f;
        }
        blk.int_g1 = vc_svf_g(f1);
        blk.int_g2 = vc_svf_g(f2);
        blk.int_g3 = vc_svf_g(f3);
    }

    /* Formant shift (+ aftertouch shift when prs_dest == 1 or 3!) */
    {
        float prs_sh = (cfg_prs_dest == 1u || cfg_prs_dest == 3u) ? (ctrl_cprs * 4.0f) : 0.0f;
        shift_ratio = fm_exp2f(((float)cur_p.formant_shift + prs_sh) * (1.0f / 12.0f));
    }

    blk.n = n;
    blk.usb_in = usb_in;
    blk.use_usb = (cur_p.mod_src == VOCO_SRC_USB) ? 1u
                : (cur_p.mod_src == VOCO_SRC_INT) ? 0u
                : (uint8_t)usb_has_sig;
    blk.frozen = frozen;
    blk.car_wave = cur_p.car_wave;
    blk.ensemble = cur_p.ensemble;
    blk.voco_lvl = (float)cur_p.voco_lvl * 0.01f;
    blk.choir_lvl = (float)cur_p.choir_lvl * 0.01f;
    blk.str_lvl = (float)cur_p.str_lvl * 0.01f;
    blk.sub_lvl = (float)cur_p.sub_lvl * 0.01f;
    blk.dry_mod = (float)cur_p.dry_mod * 0.01f;
    blk.sib_amt = (float)cur_p.sibilance * 0.01f;
    blk.car_bright = (float)cur_p.car_bright * 0.01f;
    blk.pw = 0.50f + pwm_val * 0.30f;
    blk.amp_atk = vc_env_c(cur_p.amp_atk);
    blk.amp_rel = vc_env_c(cur_p.amp_rel);

    /* 16-band vocoder coeffs */
    blk.band_k = 0.28f - (float)cur_p.band_q * 0.0018f;   /* Q ~ 3.5 .. 10.0 */
    blk.env_atk = 1.0f - fm_expf(-1.0f / (0.0045f * VC_SR));
    blk.env_rel = 1.0f - fm_expf(-1.0f / ((0.012f + (float)cur_p.env_rel * 0.0042f) * VC_SR));
    for (k = 0; k < VOCO_BANDS; k++) {
        blk.g_ana[k] = vc_svf_g(BAND_HZ[k]);
        blk.g_syn[k] = vc_svf_g(BAND_HZ[k] * shift_ratio);
    }

    /* VP-330 Human Voice Choir Male 8' <-> Female 4' formants */
    {
        float ct = (float)cur_p.choir_tone * 0.01f;
        blk.ch_g1 = vc_svf_g(340.0f + ct * 280.0f);
        blk.ch_g2 = vc_svf_g(760.0f + ct * 560.0f);
        blk.ch_g3 = vc_svf_g(2280.0f + ct * 640.0f);
    }

    /* VP-330 BBD Ensemble Chorus */
    if (cur_p.ensemble == VOCO_ENS_I) {
        blk.ens_inc_lo = 0.52f * VC_INV_SR; blk.ens_inc_hi = 5.45f * VC_INV_SR;
        blk.ens_dep_lo = 95.0f; blk.ens_dep_hi = 15.0f; blk.ens_wet = 0.65f;
    } else {
        blk.ens_inc_lo = 0.44f * VC_INV_SR; blk.ens_inc_hi = 5.95f * VC_INV_SR;
        blk.ens_dep_lo = 135.0f; blk.ens_dep_hi = 20.0f; blk.ens_wet = 0.80f;
    }

    blk.dly_tgt = 2400.0f + (float)cur_p.dly_time * 130.0f;
    blk.dly_fb  = 0.38f + (float)cur_p.dly_mix * 0.0030f;
    blk.dly_mix = (float)cur_p.dly_mix * 0.0068f;
    blk.rev_decay = 0.42f + (float)cur_p.rev_size * 0.0052f;
    blk.rev_mix = (float)cur_p.rev_mix * 0.0082f;
    blk.master_tgt = (float)master_q12 * (1.0f / 4096.0f) * 8150000.0f;

    PLAT_FAR(voco_dsp_loop)(lr, &blk);

    /* Update live 16-band spectrum meter for UI */
    meter.active_count = (uint8_t)active_cnt;
    meter.usb_active = (uint8_t)usb_has_sig;
    meter.frozen = frozen;
    {
        int32_t mp = (int32_t)(mod_peak_sm * 280.0f);
        meter.mod_peak = (uint8_t)(mp > 255 ? 255 : mp);
        for (k = 0; k < VOCO_BANDS; k++) {
            int32_t bv = (int32_t)(fx.env[k] * 520.0f);
            meter.band_env[k] = (uint8_t)(bv > 255 ? 255 : bv);
        }
    }
}
