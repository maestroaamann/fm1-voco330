/* SPDX-License-Identifier: MPL-2.0 */
/* VOCO-330: Real-Time 16-Band USB Audio-In Vocoder + Roland VP-330 Choir & Strings for FM-1.
 *
 * Interface inspired by the 1979 Roland VP-330 Vocoder Plus:
 *   - Live 16-band animated vocoder spectrum analyzer on HOME & Vocoder pages
 *   - Real-time USB Audio In routing (plat_usb_audio_route(1) + plat_usb_audio_in())
 *     with automatic seamless fallback to built-in standalone talking/beat modulator
 *   - One-tap Spectrum Freeze (ARP button), Formant Shift (-12..+12), Human Voice Choir & Strings
 *   - 32 Factory Presets (P00..P31 in ROM) + 64 Saveable User Slots (U00..U63 in flash) */

#include "fastmath.h"
#include "voco_dsp.h"
#include "voco_presets.h"

/* ------------------------------------------- 1979 Roland VP-330 panel palette */
#define VC_BG       RGB(15, 17, 21)      /* matte Roland studio black */
#define VC_CARD     RGB(26, 30, 37)      /* dark module box */
#define VC_CARD_HI  RGB(42, 48, 58)      /* highlighted card */
#define VC_BORDER   RGB(60, 68, 80)      /* crisp silkscreen border */
#define VC_SPEC_BG  RGB(12, 16, 20)      /* analyzer recessed display */
#define VC_SPEC_GRD RGB(28, 36, 44)      /* subtle analyzer grid */

#define VC_CYAN     RGB(62, 214, 228)    /* 16-band vocoder spectrum cyan */
#define VC_CORAL    RGB(242, 102, 74)    /* formant shift / alert coral */
#define VC_AMBER    RGB(246, 186, 66)    /* VP-330 Human Voice gold-amber */
#define VC_EMERALD  RGB(78, 228, 152)    /* VP-330 Strings & USB-IN live green */
#define VC_SKY      RGB(98, 186, 250)    /* freeze ice-blue / envelope sky */
#define VC_CREAM    RGB(240, 236, 226)   /* crisp Roland cream white */
#define VC_MUTED    RGB(136, 146, 160)   /* secondary legend */
#define VC_DIM      RGB(72, 80, 92)      /* inactive tone */

/* -------------------------------------------------------- flash persistence --- */
#define VC_SET_MAGIC   0x56433031u       /* "VC01" */
#define VC_USER_MAGIC  0x56435531u       /* "VCU1" */
#define VC_USER_HALF   32u
#define VC_TOTAL_SLOTS (VOCO_NFACTORY + VOCO_NUSER) /* 96 total (0..31=P00..P31, 32..95=U00..U63) */

typedef struct {
    uint32_t magic;
    int8_t   octave;
    uint8_t  slot;
    uint8_t  midi_ch;
    uint8_t  vel_curve;
    uint8_t  bend_range;
    uint8_t  prs_dest;                   /* 0=OFF, 1=SHIFT, 2=VIB, 3=BOTH */
    uint8_t  ble_off;
    uint8_t  rsv;
} vc_settings_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t rsv;
    voco_preset_t p[VC_USER_HALF];
} vc_user_bank_t;

_Static_assert(sizeof(vc_user_bank_t) <= PLAT_STORE_MAX, "vc_user_bank_t fits in store object");

static vc_settings_t set;
static vc_user_bank_t user_a PLAT_POOL;
static vc_user_bank_t user_b PLAT_POOL;

static voco_preset_t edit_p;
static uint8_t dirty;
static uint8_t save_mode;
static uint8_t save_slot;
static uint8_t save_name_idx;

/* -------------------------------------------------------------- UI pages --- */
enum {
    PG_HOME = 0,
    PG_VOC1,                             /* EDIT 1/2: Mod Src, Int Phrase, Rate, Formant Shift */
    PG_VOC2,                             /* EDIT 2/2: Band Q, Env Rel, Sibilance, Dry Mod */
    PG_CAR1,                             /* SEL  1/2: Carrier Wave, Sub, Detune, Bright */
    PG_CAR2,                             /* SEL  2/2: Choir Lvl, Male<->Fem, Strings, Voice Mode */
    PG_ENV,                              /* ENV     : Attack, Release, Vib Depth, Glide */
    PG_FX,                               /* FX      : Ensemble, Delay Mix, Rev Mix, Rev Size */
    PG_LFO,                              /* LFO     : Vib Rate, Vib Depth, Vib Delay, Spread */
    PG_GLO,                              /* GLO     : MIDI Ch, Vel Curve, Bend, Pressure Dest */
    PG_COUNT
};

static const char *const PG_NAME[PG_COUNT] = {
    "HOME", "VOCO 1/2", "VOCO 2/2", "CARR 1/2", "VP 2/2",
    "ENV/MOD", "VP FX", "VIBRATO", "GLOBAL"
};

static const char *const SRC_STR[3]    = { "AUTO", "USB IN", "INT PHR" };
static const char *const PHR_STR[6]    = { "VOWELS", "ROBOT", "DAFT", "BEAT", "CHOIR", "WHISPR" };
static const char *const CAR_STR[4]    = { "SAW", "PWM", "SUPER", "BUZZ" };
static const char *const ENS_STR[3]    = { "OFF", "ENS I", "ENS II" };
static const char *const VMODE_STR[3]  = { "POLY 6", "UNI 3", "MONO" };
static const char *const VCURVE_STR[3] = { "SOFT", "NORM", "HARD" };
static const char *const PRS_STR[4]    = { "OFF", "SHIFT", "VIB", "BOTH" };

static const char *const USER_NAMES[13] = {
    "(KEEP)", "USER VOCO", "USER ROBOT", "USER CHOIR", "USER STRNG",
    "USER TALK", "USER BEAT", "USER ANGEL", "USER SPACE", "USER FUNK",
    "USER CYBER", "USER GLASS", "USER BASS"
};

static struct {
    uint8_t  page;
    uint8_t  redraw;
    uint32_t keys, btn;
    uint8_t  vel[NKEYS], prs[NKEYS];
    int32_t  key_note[NKEYS];
    uint32_t rec_t;
    uint32_t turned_at[4];
    char     msg[2][24];
    uint32_t msg_until;
    uint32_t cpu_pct;
} ui;

static volatile uint32_t midi_rx_cnt;
static volatile uint8_t  midi_pc_pending;
static volatile uint8_t  midi_pc_val;
static volatile uint8_t  midi_cc_dirty;

/* --------------------------------------------------------- string helpers --- */
static void s_cat(char *d, const char *s)
{
    while (*d) d++;
    while (*s) *d++ = *s++;
    *d = 0;
}

static void s_copy(char *d, const char *s, uint32_t max)
{
    uint32_t i;
    for (i = 0; i + 1u < max && s && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

static void s_int(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0) *b++ = '-';
    while (n) *b++ = t[--n];
    *b = 0;
}

static void s_signed(int32_t v, char *b)
{
    if (v > 0) { *b++ = '+'; s_int(v, b); }
    else s_int(v, b);
}

static void s_slot_tag(uint32_t slot, char *b)
{
    uint32_t n = (slot < VOCO_NFACTORY) ? slot : (slot - VOCO_NFACTORY);
    b[0] = (slot < VOCO_NFACTORY) ? 'P' : 'U';
    b[1] = (char)('0' + (n / 10u) % 10u);
    b[2] = (char)('0' + n % 10u);
    b[3] = 0;
}

/* ------------------------------------------------------ preset persistence --- */
static voco_preset_t *user_ptr(uint32_t uidx)
{
    uidx &= 63u;
    if (uidx < VC_USER_HALF) return &user_a.p[uidx];
    return &user_b.p[uidx - VC_USER_HALF];
}

static const voco_preset_t *slot_ptr(uint32_t slot)
{
    if (slot < VOCO_NFACTORY) return &VOCO_FACTORY[slot];
    return user_ptr(slot - VOCO_NFACTORY);
}

static void init_user_slot(voco_preset_t *dst, uint32_t uidx)
{
    *dst = VOCO_FACTORY[VOCO_NFACTORY - 1u];
    dst->name[0] = 'U'; dst->name[1] = 'S'; dst->name[2] = 'E'; dst->name[3] = 'R';
    dst->name[4] = ' ';
    dst->name[5] = (char)('0' + (uidx / 10u) % 10u);
    dst->name[6] = (char)('0' + uidx % 10u);
    dst->name[7] = 0;
}

static void user_banks_default(void)
{
    uint32_t i;
    user_a.magic = VC_USER_MAGIC; user_a.version = 1u; user_a.count = VC_USER_HALF; user_a.rsv = 0u;
    user_b.magic = VC_USER_MAGIC; user_b.version = 1u; user_b.count = VC_USER_HALF; user_b.rsv = 0u;
    for (i = 0; i < VOCO_NUSER; i++)
        init_user_slot(user_ptr(i), i);
}

static void settings_defaults(void)
{
    set.magic = VC_SET_MAGIC;
    set.octave = 0;
    set.slot = 0u;
    set.midi_ch = 0u;
    set.vel_curve = 1u;
    set.bend_range = 2u;
    set.prs_dest = 1u;
    set.ble_off = 0u;
    set.rsv = 0u;
}

static void sanitize_preset(voco_preset_t *p)
{
    p->name[11] = 0;
    if (p->voco_lvl > 100u) p->voco_lvl = 95u;
    if (p->choir_lvl > 100u) p->choir_lvl = 0u;
    if (p->str_lvl > 100u) p->str_lvl = 0u;
    if (p->choir_tone > 100u) p->choir_tone = 50u;
    if (p->mod_src > 2u) p->mod_src = VOCO_SRC_AUTO;
    if (p->int_phrase > 5u) p->int_phrase = VOCO_PHR_VOWELS;
    if (p->int_rate > 100u) p->int_rate = 48u;
    if (p->formant_shift < -12) p->formant_shift = -12;
    if (p->formant_shift > 12)  p->formant_shift = 12;
    if (p->band_q > 100u) p->band_q = 60u;
    if (p->env_rel > 100u) p->env_rel = 24u;
    if (p->sibilance > 100u) p->sibilance = 50u;
    if (p->dry_mod > 100u) p->dry_mod = 0u;
    if (p->car_wave > 3u) p->car_wave = VOCO_CAR_BUZZ;
    if (p->sub_lvl > 100u) p->sub_lvl = 20u;
    if (p->detune > 100u) p->detune = 24u;
    if (p->car_bright > 100u) p->car_bright = 75u;
    if (p->amp_atk > 100u) p->amp_atk = 8u;
    if (p->amp_rel > 100u) p->amp_rel = 32u;
    if (p->vib_rate > 100u) p->vib_rate = 44u;
    if (p->vib_depth > 100u) p->vib_depth = 8u;
    if (p->vib_delay > 100u) p->vib_delay = 40u;
    if (p->glide > 100u) p->glide = 0u;
    if (p->voice_mode > 2u) p->voice_mode = 0u;
    if (p->ensemble > 2u) p->ensemble = VOCO_ENS_I;
    if (p->dly_mix > 100u) p->dly_mix = 14u;
    if (p->dly_time > 100u) p->dly_time = 48u;
    if (p->rev_mix > 100u) p->rev_mix = 36u;
    if (p->rev_size > 100u) p->rev_size = 62u;
    if (p->spread > 100u) p->spread = 60u;
}

static void load_slot(uint32_t slot)
{
    if (slot >= VC_TOTAL_SLOTS) slot = 0u;
    set.slot = (uint8_t)slot;
    edit_p = *slot_ptr(slot);
    sanitize_preset(&edit_p);
    dirty = 0u;
    save_mode = 0u;
    voco_dsp_set_freeze(0);
    voco_dsp_set_preset(&edit_p);
    ui.redraw = 1u;
}

static void store_load_all(void)
{
    uint32_t i;
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != VC_SET_MAGIC
        || set.octave < -2 || set.octave > 2 || set.slot >= VC_TOTAL_SLOTS || set.midi_ch > 16u
        || set.vel_curve > 2u || set.bend_range < 1u || set.bend_range > 12u
        || set.prs_dest > 3u || set.ble_off > 1u) {
        settings_defaults();
    }
    user_banks_default();
    if (plat_store_load(OBJ_USER_A, &user_a, sizeof user_a) != (int)sizeof user_a
        || user_a.magic != VC_USER_MAGIC || user_a.count != VC_USER_HALF) {
        user_a.magic = VC_USER_MAGIC; user_a.version = 1u; user_a.count = VC_USER_HALF; user_a.rsv = 0u;
        for (i = 0; i < VC_USER_HALF; i++) init_user_slot(&user_a.p[i], i);
    }
    if (plat_store_load(OBJ_USER_B, &user_b, sizeof user_b) != (int)sizeof user_b
        || user_b.magic != VC_USER_MAGIC || user_b.count != VC_USER_HALF) {
        user_b.magic = VC_USER_MAGIC; user_b.version = 1u; user_b.count = VC_USER_HALF; user_b.rsv = 0u;
        for (i = 0; i < VC_USER_HALF; i++) init_user_slot(&user_b.p[i], VC_USER_HALF + i);
    }
}

int voco_ble_off(void) { return set.ble_off; }

/* ------------------------------------------------------------- MIDI input --- */
static void midi_in_poll(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu;
        uint32_t d1 = (pkt >> 16) & 0x7Fu;
        uint32_t d2 = (pkt >> 24) & 0x7Fu;
        uint32_t cmd = st & 0xF0u;
        uint32_t ch = (st & 0x0Fu) + 1u;
        (void)port;

        if (st >= 0xF8u) continue;
        if (set.midi_ch != 0u && ch != set.midi_ch) continue;
        midi_rx_cnt++;

        if (cmd == 0x90u && d2 > 0u) {
            voco_dsp_note_on((int32_t)d1, (uint8_t)d2);
        } else if (cmd == 0x80u || (cmd == 0x90u && d2 == 0u)) {
            voco_dsp_note_off((int32_t)d1);
        } else if (cmd == 0xA0u) {
            voco_dsp_poly_pressure((int32_t)d1, (uint8_t)d2);
        } else if (cmd == 0xD0u) {
            voco_dsp_channel_pressure((uint8_t)d1);
        } else if (cmd == 0xE0u) {
            voco_dsp_pitch_bend(((int32_t)d1 | ((int32_t)d2 << 7)) - 8192);
        } else if (cmd == 0xC0u) {
            if (d1 < VC_TOTAL_SLOTS) {
                midi_pc_val = (uint8_t)d1;
                midi_pc_pending = 1u;
            }
        } else if (cmd == 0xB0u) {
            uint8_t pct = (uint8_t)((d2 * 100u + 63u) / 127u);
            if (d1 == 1u)       voco_dsp_mod_wheel((uint8_t)d2);
            else if (d1 == 64u) voco_dsp_sustain(d2 >= 64u ? 1u : 0u);
            else if (d1 == 66u) voco_dsp_set_freeze(d2 >= 64u ? 1 : 0);
            else if (d1 == 120u || d1 == 123u) voco_dsp_all_notes_off();
            else if (d1 == 74u) { edit_p.formant_shift = (int8_t)(((int32_t)d2 * 24) / 127 - 12); midi_cc_dirty = 1u; }
            else if (d1 == 71u) { edit_p.band_q = pct; midi_cc_dirty = 1u; }
            else if (d1 == 72u) { edit_p.env_rel = pct; midi_cc_dirty = 1u; }
            else if (d1 == 91u) { edit_p.rev_mix = pct; midi_cc_dirty = 1u; }
            if (midi_cc_dirty)
                voco_dsp_set_preset(&edit_p);
        }
    }
}

/* ------------------------------------------------------- platform audio --- */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    midi_in_poll();
    voco_dsp_render(lr, plat_usb_audio_in(), n, master_q12);
}

void app_panic(void) { voco_dsp_panic(); }

void app_init(void)
{
    uint32_t i;
    for (i = 0; i < NKEYS; i++) ui.key_note[i] = -1;
    voco_dsp_init();
    store_load_all();
    voco_dsp_set_global(set.bend_range, set.vel_curve, set.prs_dest);
    load_slot(set.slot);
    /* Route incoming USB audio straight into our 16-band vocoder analysis bank! */
    plat_usb_audio_route(1);
}

/* ----------------------------------------------------------- app_say / TTS --- */
void app_say(const char *a, const char *b)
{
    char t[48];
    s_copy(ui.msg[0], a, 24u);
    s_copy(ui.msg[1], b, 24u);
    ui.msg_until = plat_ms() + 1150u;
    ui.redraw = 1u;
    if (ann_on()) {
        t[0] = 0;
        s_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) { s_cat(t, " "); s_cat(t, ui.msg[1]); }
        ann_say(t, 0, ANN_NOW);
    }
}

static void speak(void)
{
    if (ann_on() && ann_where()) {
        char t[96], tag[6];
        s_slot_tag(set.slot, tag);
        t[0] = 0;
        s_cat(t, "VOCO-330 "); s_cat(t, tag); s_cat(t, " ");
        s_cat(t, edit_p.name); s_cat(t, ". "); s_cat(t, PG_NAME[ui.page]);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

/* --------------------------------------------------- parameter adjustment --- */
static void apply_edit(const char *lbl, const char *val)
{
    dirty = 1u;
    voco_dsp_set_preset(&edit_p);
    app_say(lbl, val);
}

static int32_t adj_u8(uint8_t *p, int32_t d, int32_t lo, int32_t hi)
{
    int32_t v = clamp((int32_t)*p + d, lo, hi);
    *p = (uint8_t)v;
    return v;
}

static int32_t adj_i8(int8_t *p, int32_t d, int32_t lo, int32_t hi)
{
    int32_t v = clamp((int32_t)*p + d, lo, hi);
    *p = (int8_t)v;
    return v;
}

static void turn_knob(uint32_t k, int32_t d)
{
    char b[16];
    int32_t v;
    int32_t step = (d > 1 || d < -1) ? d * 2 : d;

    ui.turned_at[k] = plat_ms();

    if (save_mode) {
        if (k == 0u) {
            int32_t ni = (int32_t)save_name_idx + d;
            while (ni < 0) ni += 13;
            while (ni >= 13) ni -= 13;
            save_name_idx = (uint8_t)ni;
            ui.redraw = 1u;
        }
        return;
    }

    switch (ui.page) {
    case PG_HOME:
        if (k == 0u) {
            v = adj_u8(&edit_p.voco_lvl, step * 2, 0, 100);
            s_int(v, b); apply_edit("VOCODER", b);
        } else if (k == 1u) {
            v = adj_i8(&edit_p.formant_shift, d, -12, 12);
            s_signed(v, b); s_cat(b, " ST");
            apply_edit("FORMANT", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.choir_lvl, step * 2, 0, 100);
            s_int(v, b); apply_edit("CHOIR", b);
        } else {
            v = adj_u8(&edit_p.str_lvl, step * 2, 0, 100);
            s_int(v, b); apply_edit("STRINGS", b);
        }
        break;

    case PG_VOC1:
        if (k == 0u) {
            v = adj_u8(&edit_p.mod_src, d, 0, 2);
            apply_edit("MOD SRC", SRC_STR[v]);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.int_phrase, d, 0, 5);
            apply_edit("PHRASE", PHR_STR[v]);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.int_rate, step * 2, 0, 100);
            s_int(v, b); apply_edit("PHR RATE", b);
        } else {
            v = adj_i8(&edit_p.formant_shift, d, -12, 12);
            s_signed(v, b); s_cat(b, " ST");
            apply_edit("FORMANT", b);
        }
        break;

    case PG_VOC2:
        if (k == 0u) {
            v = adj_u8(&edit_p.band_q, step * 2, 0, 100);
            s_int(v, b); apply_edit("BAND Q", b);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.env_rel, step * 2, 0, 100);
            s_int(v, b); apply_edit("ENV REL", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.sibilance, step * 2, 0, 100);
            s_int(v, b); apply_edit("SIBILANC", b);
        } else {
            v = adj_u8(&edit_p.dry_mod, step * 2, 0, 100);
            s_int(v, b); apply_edit("DRY MOD", b);
        }
        break;

    case PG_CAR1:
        if (k == 0u) {
            v = adj_u8(&edit_p.car_wave, d, 0, 3);
            apply_edit("CARRIER", CAR_STR[v]);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.sub_lvl, step * 2, 0, 100);
            s_int(v, b); apply_edit("SUB OCT", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.detune, step * 2, 0, 100);
            s_int(v, b); apply_edit("DETUNE", b);
        } else {
            v = adj_u8(&edit_p.car_bright, step * 2, 0, 100);
            s_int(v, b); apply_edit("BRIGHT", b);
        }
        break;

    case PG_CAR2:
        if (k == 0u) {
            v = adj_u8(&edit_p.choir_lvl, step * 2, 0, 100);
            s_int(v, b); apply_edit("CHOIR", b);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.choir_tone, step * 2, 0, 100);
            s_int(v, b); apply_edit("M8'<->F4'", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.str_lvl, step * 2, 0, 100);
            s_int(v, b); apply_edit("STRINGS", b);
        } else {
            v = adj_u8(&edit_p.voice_mode, d, 0, 2);
            voco_dsp_all_notes_off();
            apply_edit("VOICE", VMODE_STR[v]);
        }
        break;

    case PG_ENV:
        if (k == 0u) {
            v = adj_u8(&edit_p.amp_atk, step * 2, 0, 100);
            s_int(v, b); apply_edit("ATTACK", b);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.amp_rel, step * 2, 0, 100);
            s_int(v, b); apply_edit("RELEASE", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.vib_depth, step * 2, 0, 100);
            s_int(v, b); apply_edit("VIB DPTH", b);
        } else {
            v = adj_u8(&edit_p.glide, step * 2, 0, 100);
            s_int(v, b); apply_edit("GLIDE", b);
        }
        break;

    case PG_FX:
        if (k == 0u) {
            v = adj_u8(&edit_p.ensemble, d, 0, 2);
            apply_edit("ENSEMBLE", ENS_STR[v]);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.dly_mix, step * 2, 0, 100);
            s_int(v, b); apply_edit("DELAY", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.rev_mix, step * 2, 0, 100);
            s_int(v, b); apply_edit("REVERB", b);
        } else {
            v = adj_u8(&edit_p.rev_size, step * 2, 0, 100);
            s_int(v, b); apply_edit("REV SIZE", b);
        }
        break;

    case PG_LFO:
        if (k == 0u) {
            v = adj_u8(&edit_p.vib_rate, step * 2, 0, 100);
            s_int(v, b); apply_edit("VIB RATE", b);
        } else if (k == 1u) {
            v = adj_u8(&edit_p.vib_depth, step * 2, 0, 100);
            s_int(v, b); apply_edit("VIB DPTH", b);
        } else if (k == 2u) {
            v = adj_u8(&edit_p.vib_delay, step * 2, 0, 100);
            s_int(v, b); apply_edit("VIB DLY", b);
        } else {
            v = adj_u8(&edit_p.spread, step * 2, 0, 100);
            s_int(v, b); apply_edit("SPREAD", b);
        }
        break;

    case PG_GLO:
        if (k == 0u) {
            v = adj_u8(&set.midi_ch, d, 0, 16);
            if (v == 0) app_say("MIDI CH", "OMNI");
            else { s_int(v, b); app_say("MIDI CH", b); }
        } else if (k == 1u) {
            v = adj_u8(&set.vel_curve, d, 0, 2);
            voco_dsp_set_global(set.bend_range, set.vel_curve, set.prs_dest);
            app_say("VEL CRV", VCURVE_STR[v]);
        } else if (k == 2u) {
            v = adj_u8(&set.bend_range, d, 1, 12);
            voco_dsp_set_global(set.bend_range, set.vel_curve, set.prs_dest);
            s_int(v, b); s_cat(b, " ST");
            app_say("BEND", b);
        } else {
            v = adj_u8(&set.prs_dest, d, 0, 3);
            voco_dsp_set_global(set.bend_range, set.vel_curve, set.prs_dest);
            app_say("PRESSURE", PRS_STR[v]);
        }
        break;

    default:
        break;
    }
}

static void save_confirm_write(void)
{
    int rc_p, rc_s;
    char tag[6];
    if (save_name_idx > 0u && save_name_idx < 13u)
        s_copy(edit_p.name, USER_NAMES[save_name_idx], 12u);

    *user_ptr(save_slot) = edit_p;
    set.slot = (uint8_t)(VOCO_NFACTORY + save_slot);
    save_mode = 0u;

    voco_dsp_all_notes_off();
    if (save_slot < VC_USER_HALF)
        rc_p = plat_store_save(OBJ_USER_A, &user_a, sizeof user_a);
    else
        rc_p = plat_store_save(OBJ_USER_B, &user_b, sizeof user_b);
    rc_s = plat_store_save(OBJ_SETTINGS, &set, sizeof set);

    s_slot_tag(set.slot, tag);
    if (rc_p == 0 && rc_s == 0) {
        dirty = 0u;
        app_say("STORED", tag);
    } else {
        app_say("SAVE", "FAILED");
    }
}

/* ----------------------------------------------------------- input handler --- */
static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;

    if (midi_pc_pending) {
        uint8_t pc = midi_pc_val;
        midi_pc_pending = 0u;
        load_slot(pc);
        {
            char tag[6];
            s_slot_tag(pc, tag);
            app_say(tag, edit_p.name);
        }
    }
    if (midi_cc_dirty) {
        midi_cc_dirty = 0u;
        dirty = 1u;
        ui.redraw = 1u;
    }

    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            int32_t note = 53 + (int32_t)k + 12 * set.octave;
            ui.vel[k] = (uint8_t)v;
            ui.prs[k] = 0u;
            ui.key_note[k] = note;
            voco_dsp_note_on(note, (uint8_t)v);
            plat_midi_send(0x09u | (0x90u << 8) | ((uint32_t)note << 16) | (v << 24), TO_USB | TO_BLE);
        } else if (!(keys & bit) && (ui.keys & bit)) {
            int32_t note = ui.key_note[k];
            ui.prs[k] = 0u;
            ui.key_note[k] = -1;
            if (note >= 0) {
                voco_dsp_note_off(note);
                plat_midi_send(0x08u | (0x80u << 8) | ((uint32_t)note << 16), TO_USB | TO_BLE);
            }
        } else if ((keys & bit) && touch_pressure(k) != ui.prs[k]) {
            int32_t note = ui.key_note[k];
            ui.prs[k] = touch_pressure(k);
            if (note >= 0) {
                voco_dsp_poly_pressure(note, ui.prs[k]);
                plat_midi_send(0x0Au | (0xA0u << 8) | ((uint32_t)note << 16) | ((uint32_t)ui.prs[k] << 24),
                               TO_USB | TO_BLE);
            }
            ui.redraw = 1u;
        }
    }

    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;

        if (save_mode && k != B_SAVE) {
            save_mode = 0u;
            app_say("SAVE", "CANCEL");
            continue;
        }

        if (k == B_HOME) {
            ui.page = PG_HOME; ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_EDIT) {
            ui.page = (ui.page == PG_VOC1) ? PG_VOC2 : PG_VOC1;
            ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_SEL) {
            ui.page = (ui.page == PG_CAR1) ? PG_CAR2 : PG_CAR1;
            ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_ENV) {
            ui.page = PG_ENV; ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_FX) {
            ui.page = PG_FX; ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_LFO) {
            ui.page = PG_LFO; ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_GLO) {
            ui.page = PG_GLO; ui.msg_until = 0u; ui.redraw = 1u;
        } else if (k == B_OCTDN || k == B_OCTUP) {
            int32_t o = clamp(set.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
            if (o != set.octave) {
                char b[6];
                set.octave = (int8_t)o;
                s_signed(o, b);
                app_say("OCTAVE", b);
            }
        } else if (k == B_PLAY) {
            int on = !voco_dsp_demo_running();
            voco_dsp_demo_toggle(on);
            app_say("DEMO", on ? "PLAY" : "STOP");
        } else if (k == B_ARP) {
            /* One-tap 16-Band Spectrum Freeze! */
            int fz = !voco_dsp_frozen();
            voco_dsp_set_freeze(fz);
            app_say("FREEZE", fz ? "LOCKED" : "LIVE");
        } else if (k == B_SEQ) {
            uint32_t next = (set.slot < VOCO_NFACTORY)
                          ? (VOCO_NFACTORY + (set.slot % VOCO_NUSER))
                          : ((set.slot - VOCO_NFACTORY) % VOCO_NFACTORY);
            char tag[6];
            load_slot(next);
            s_slot_tag(next, tag);
            app_say(next < VOCO_NFACTORY ? "PRESET" : "USER", tag);
        } else if (k == B_SAVE) {
            if (!save_mode) {
                save_mode = 1u;
                save_slot = (set.slot >= VOCO_NFACTORY) ? (uint8_t)(set.slot - VOCO_NFACTORY) : 0u;
                save_name_idx = 0u;
                ui.msg_until = 0u;
                ui.redraw = 1u;
            } else {
                save_confirm_write();
            }
        } else if (k == B_REC && FM1B_BLE) {
            ui.rec_t = plat_ms();
        }
    }

    if (FM1B_BLE && ui.rec_t) {
        if ((btn >> B_REC) & 1u) {
            if (plat_ms() - ui.rec_t >= 1000u) {
                ui.rec_t = 0u;
                set.ble_off = (uint8_t)!set.ble_off;
                plat_ble_enable(!set.ble_off);
                plat_store_save(OBJ_SETTINGS, &set, sizeof set);
                app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
            }
        } else {
            ui.rec_t = 0u;
            voco_dsp_all_notes_off();
            app_say("VOICES", "MUTED");
        }
    }

    if ((e = plat_enc(EN_PRESET)) != 0) {
        if (save_mode) {
            int32_t s = (int32_t)save_slot + e;
            while (s < 0) s += (int32_t)VOCO_NUSER;
            while (s >= (int32_t)VOCO_NUSER) s -= (int32_t)VOCO_NUSER;
            save_slot = (uint8_t)s;
            ui.redraw = 1u;
        } else {
            int32_t idx = (int32_t)set.slot + e;
            while (idx < 0) idx += (int32_t)VC_TOTAL_SLOTS;
            while (idx >= (int32_t)VC_TOTAL_SLOTS) idx -= (int32_t)VC_TOTAL_SLOTS;
            load_slot((uint32_t)idx);
            {
                char tag[6];
                s_slot_tag((uint32_t)idx, tag);
                app_say(tag, edit_p.name);
            }
        }
    }

    if ((e = plat_enc(EN_SELECT)) != 0) {
        if (!save_mode) {
            int32_t pg = (int32_t)ui.page + e;
            while (pg < 0) pg += PG_COUNT;
            while (pg >= PG_COUNT) pg -= PG_COUNT;
            ui.page = (uint8_t)pg;
            ui.msg_until = 0u;
            ui.redraw = 1u;
        }
    }

    if ((e = plat_enc(EN_ALGO)) != 0) {
        if (!save_mode) {
            int32_t v = adj_u8(&edit_p.mod_src, e, 0, 2);
            apply_edit("MOD SRC", SRC_STR[v]);
        }
    }

    for (k = 0; k < 4u; k++) {
        if ((e = plat_enc((int)(EN_K1 + k))) != 0)
            turn_knob(k, e);
    }

    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1u;
    ui.keys = keys;
    ui.btn = btn;

    {
        uint32_t bleds = 0u;
        if (ui.page == PG_HOME) bleds |= 1u << B_HOME;
        else if (ui.page == PG_VOC1 || ui.page == PG_VOC2) bleds |= 1u << B_EDIT;
        else if (ui.page == PG_CAR1 || ui.page == PG_CAR2) bleds |= 1u << B_SEL;
        else if (ui.page == PG_ENV) bleds |= 1u << B_ENV;
        else if (ui.page == PG_FX)  bleds |= 1u << B_FX;
        else if (ui.page == PG_LFO) bleds |= 1u << B_LFO;
        else if (ui.page == PG_GLO) bleds |= 1u << B_GLO;
        if (dirty || save_mode) bleds |= 1u << B_SAVE;
        if (voco_dsp_frozen()) bleds |= 1u << B_ARP;
        if (set.slot >= VOCO_NFACTORY) bleds |= 1u << B_SEQ;
        if (voco_dsp_demo_running()) bleds |= 1u << B_PLAY;
        plat_play_red(0);
        plat_glow(1);
        plat_leds(bleds | btn, keys);
    }
}

void app_input_only(void) { input(); }

/* ----------------------------------------------------------- UI drawing --- */

static void draw_card(int32_t x, int32_t y, int32_t w, int32_t h,
                      const char *ktag, const char *label, const char *val,
                      int32_t pct, int lit, uint16_t accent)
{
    uint16_t bg = lit ? VC_CARD_HI : VC_CARD;
    uint16_t br = lit ? accent : VC_BORDER;
    int32_t bw = w - 10;
    int32_t fill = (clamp(pct, 0, 100) * bw) / 100;
    int compact = (w < 80);

    cv_rect(x, y, w, h, br);
    cv_rect(x + 1, y + 1, w - 2, h - 2, bg);
    cv_rect(x + 1, y + 1, w - 2, compact ? 14 : 15, lit ? accent : RGB(34, 39, 48));

    if (compact) {
        cv_text(x + 3, y + 2, &FONT_T, ktag, lit ? C_BLACK : accent);
        cv_text(x + 14, y + 2, &FONT_T, label, lit ? C_BLACK : VC_CREAM);
        cv_text(x + (w - text_w(&FONT_B, val)) / 2, y + 21, &FONT_B, val, C_WHITE);
    } else {
        cv_text(x + 5, y + 2, &FONT_XS, ktag, lit ? C_BLACK : accent);
        cv_text(x + 25, y + 2, &FONT_XS, label, lit ? C_BLACK : VC_CREAM);
        cv_text(x + (w - text_w(&FONT_B, val)) / 2, y + 20, &FONT_B, val, C_WHITE);
    }

    cv_rect(x + 5, y + h - 8, bw, 4, VC_BG);
    if (fill > 0)
        cv_rect(x + 5, y + h - 8, fill, 4, accent);
}

/* Live 16-Band Animated Vocoder Spectrum Analyzer */
static void draw_spectrum(int32_t x, int32_t y, int32_t w, int32_t h, const voco_meter_t *m, int show_hdr)
{
    uint32_t i;
    int32_t base = y + h - 4;
    int32_t max_h = h - (show_hdr ? 20 : 8);
    if (max_h < 10) max_h = 10;

    cv_rect(x, y, w, h, m->frozen ? VC_SKY : VC_BORDER);
    cv_rect(x + 1, y + 1, w - 2, h - 2, VC_SPEC_BG);
    cv_rect(x + 4, base, w - 8, 1, VC_SPEC_GRD);
    cv_rect(x + 4, base - max_h / 2, w - 8, 1, VC_SPEC_GRD);

    for (i = 0; i < VOCO_BANDS; i++) {
        int32_t bx = x + 6 + (int32_t)i * 13 + ((int32_t)i / 4) * 2;
        int32_t bh = ((int32_t)m->band_env[i] * max_h) / 255;
        uint16_t col = m->frozen ? VC_SKY
                     : (i < 5u) ? VC_EMERALD
                     : (i < 11u) ? VC_CYAN : VC_CORAL;
        if (bh < 2) bh = 2;
        cv_rect(bx, base - bh, 10, bh, col);
        cv_rect(bx, base - bh, 10, 2, C_WHITE);
    }

    if (show_hdr) {
        const char *ms = m->frozen ? "FROZEN"
                       : (m->usb_active && edit_p.mod_src != VOCO_SRC_INT) ? "USB LIVE"
                       : (edit_p.mod_src == VOCO_SRC_USB) ? "WAIT USB" : PHR_STR[edit_p.int_phrase];
        uint16_t mc = m->frozen ? VC_SKY
                    : (m->usb_active && edit_p.mod_src != VOCO_SRC_INT) ? VC_EMERALD
                    : (edit_p.mod_src == VOCO_SRC_USB) ? VC_CORAL : VC_AMBER;
        cv_text(x + 6, y + 3, &FONT_T, "16-BAND", VC_CYAN);
        cv_text(x + 52, y + 3, &FONT_T, ms, mc);

        /* Live Input Level bar on top-right */
        {
            int32_t iw = ((int32_t)m->mod_peak * 46) / 255;
            cv_text(x + w - 76, y + 3, &FONT_T, "IN", VC_MUTED);
            cv_rect(x + w - 58, y + 5, 50, 5, VC_CARD);
            if (iw > 0) cv_rect(x + w - 58, y + 5, iw, 5, m->usb_active ? VC_EMERALD : VC_AMBER);
        }
    }
}

static void draw(void)
{
    voco_meter_t m;
    uint32_t i, now = plat_ms();
    char b0[16], b1[16], b2[16], b3[16];
    char tag[6];
    int lit[4];

    voco_dsp_get_meter(&m);
    for (i = 0; i < 4u; i++)
        lit[i] = (ui.turned_at[i] && now - ui.turned_at[i] < 450u) ? 1 : 0;

    /* ===== TOP HEADER (240 x 50) ===== */
    cv_begin(240, 50, VC_BG);
    cv_text(6, 2, &FONT_XS, "VOCO-330", VC_CYAN);

    /* Status badges: USB IN / FRZ / DEMO / BLE */
    if (m.frozen)
        cv_text(68, 2, &FONT_T, "FRZ", VC_SKY);
    else if (m.usb_active)
        cv_text(68, 2, &FONT_T, "USB IN", VC_EMERALD);
    else if (voco_dsp_demo_running())
        cv_text(68, 2, &FONT_T, "DEMO", VC_AMBER);
    else if (FM1B_BLE)
        cv_text(68, 2, &FONT_T, "BLE", plat_ble_connected() ? VC_SKY : VC_DIM);

    {
        const char *pt = save_mode ? "SAVE PATCH" : PG_NAME[ui.page];
        int32_t pw = text_w(&FONT_T, pt) + 8;
        uint16_t pc = save_mode ? VC_CORAL
                    : (ui.page == PG_HOME) ? VC_CYAN
                    : (ui.page == PG_VOC1 || ui.page == PG_VOC2) ? VC_CYAN
                    : (ui.page == PG_CAR1 || ui.page == PG_CAR2) ? VC_AMBER
                    : (ui.page == PG_ENV) ? VC_SKY
                    : (ui.page == PG_FX)  ? VC_EMERALD : VC_CREAM;
        cv_rect(234 - pw, 2, pw, 13, pc);
        cv_text(234 - pw + 4, 3, &FONT_T, pt, C_BLACK);
    }

    cv_rect(4, 18, 232, 1, VC_CYAN);

    /* Preset Strip or Toast */
    cv_rect(4, 21, 232, 27, VC_CARD);
    if (now < ui.msg_until) {
        int32_t x = cv_text(10, 26, &FONT_B, ui.msg[0], VC_CREAM);
        cv_text(x + 8, 26, &FONT_B, ui.msg[1], VC_CYAN);
    } else {
        uint16_t bcol = (set.slot < VOCO_NFACTORY) ? VC_CYAN : VC_EMERALD;
        s_slot_tag(set.slot, tag);
        cv_rect(7, 24, 34, 21, bcol);
        cv_text(11, 27, &FONT_XS, tag, C_BLACK);
        {
            int32_t x = cv_text(47, 26, &FONT_B, edit_p.name, C_WHITE);
            if (dirty) cv_text(x + 3, 26, &FONT_B, "*", VC_CORAL);
        }
        {
            const char *st = SRC_STR[edit_p.mod_src];
            int32_t sw = text_w(&FONT_T, st) + 8;
            cv_rect(232 - sw, 27, sw, 14, VC_BG);
            cv_text(232 - sw + 4, 28, &FONT_T, st, m.usb_active ? VC_EMERALD : VC_AMBER);
        }
    }
    cv_blit(0, 0);

    /* ===== MAIN WORKSPACE (240 x 136, y=50) ===== */
    cv_begin(240, 136, VC_BG);

    if (save_mode) {
        char utag[6];
        s_slot_tag(VOCO_NFACTORY + save_slot, utag);
        cv_rect(8, 4, 224, 128, VC_CYAN);
        cv_rect(9, 5, 222, 126, VC_CARD);
        cv_text(18, 12, &FONT_B, "SAVE USER PATCH", VC_CYAN);
        cv_text(18, 36, &FONT_XS, "SLOT (PRESET KNOB):", VC_MUTED);
        cv_rect(18, 52, 46, 22, VC_EMERALD);
        cv_text(27, 56, &FONT_B, utag, C_BLACK);
        cv_text(72, 56, &FONT_B, user_ptr(save_slot)->name, VC_CREAM);
        cv_text(18, 82, &FONT_XS, "NAME (K1):", VC_MUTED);
        cv_text(90, 82, &FONT_XS, save_name_idx == 0u ? edit_p.name : USER_NAMES[save_name_idx], VC_AMBER);
        cv_rect(18, 104, 204, 22, VC_CYAN);
        cv_text(18 + (204 - text_w(&FONT_XS, "PRESS SAVE TO STORE")) / 2, 108,
                &FONT_XS, "PRESS SAVE TO STORE", C_BLACK);
    } else if (ui.page == PG_HOME) {
        draw_spectrum(6, 3, 228, 68, &m, 1);
        s_int(edit_p.voco_lvl, b0);
        s_signed(edit_p.formant_shift, b1);
        s_int(edit_p.choir_lvl, b2);
        s_int(edit_p.str_lvl, b3);
        draw_card(6,   75, 54, 57, "1", "VOC", b0, edit_p.voco_lvl, lit[0], VC_CYAN);
        draw_card(64,  75, 54, 57, "2", "SHF", b1, ((int32_t)edit_p.formant_shift + 12) * 100 / 24, lit[1], VC_CORAL);
        draw_card(122, 75, 54, 57, "3", "CHR", b2, edit_p.choir_lvl, lit[2], VC_AMBER);
        draw_card(180, 75, 54, 57, "4", "STR", b3, edit_p.str_lvl, lit[3], VC_EMERALD);
    } else if (ui.page == PG_VOC1) {
        draw_spectrum(6, 2, 228, 30, &m, 0);
        s_int(edit_p.int_rate, b2);
        s_signed(edit_p.formant_shift, b3); s_cat(b3, " ST");
        draw_card(6,   36, 112, 47, "K1", "MOD SRC",  SRC_STR[edit_p.mod_src], (int32_t)edit_p.mod_src * 50, lit[0], VC_EMERALD);
        draw_card(122, 36, 112, 47, "K2", "PHRASE",   PHR_STR[edit_p.int_phrase], (int32_t)edit_p.int_phrase * 20, lit[1], VC_AMBER);
        draw_card(6,   87, 112, 47, "K3", "PHR RATE", b2, edit_p.int_rate, lit[2], VC_CYAN);
        draw_card(122, 87, 112, 47, "K4", "FORMANT",  b3, ((int32_t)edit_p.formant_shift + 12) * 100 / 24, lit[3], VC_CORAL);
    } else if (ui.page == PG_VOC2) {
        draw_spectrum(6, 2, 228, 30, &m, 0);
        s_int(edit_p.band_q, b0);
        s_int(edit_p.env_rel, b1);
        s_int(edit_p.sibilance, b2);
        s_int(edit_p.dry_mod, b3);
        draw_card(6,   36, 112, 47, "K1", "BAND Q",   b0, edit_p.band_q, lit[0], VC_CYAN);
        draw_card(122, 36, 112, 47, "K2", "ENV REL",  b1, edit_p.env_rel, lit[1], VC_SKY);
        draw_card(6,   87, 112, 47, "K3", "SIBILANC", b2, edit_p.sibilance, lit[2], VC_CORAL);
        draw_card(122, 87, 112, 47, "K4", "DRY MOD",  b3, edit_p.dry_mod, lit[3], VC_AMBER);
    } else if (ui.page == PG_CAR1) {
        s_int(edit_p.sub_lvl, b1);
        s_int(edit_p.detune, b2);
        s_int(edit_p.car_bright, b3);
        draw_card(6,   6, 112, 59, "K1", "CARRIER", CAR_STR[edit_p.car_wave], (int32_t)edit_p.car_wave * 33, lit[0], VC_AMBER);
        draw_card(122, 6, 112, 59, "K2", "SUB OCT", b1, edit_p.sub_lvl, lit[1], VC_AMBER);
        draw_card(6,  70, 112, 59, "K3", "DETUNE",  b2, edit_p.detune, lit[2], VC_CYAN);
        draw_card(122,70, 112, 59, "K4", "BRIGHT",  b3, edit_p.car_bright, lit[3], VC_CORAL);
    } else if (ui.page == PG_CAR2) {
        s_int(edit_p.choir_lvl, b0);
        s_int(edit_p.choir_tone, b1);
        s_int(edit_p.str_lvl, b2);
        draw_card(6,   6, 112, 59, "K1", "CHOIR",     b0, edit_p.choir_lvl, lit[0], VC_AMBER);
        draw_card(122, 6, 112, 59, "K2", "M8'<->F4'", b1, edit_p.choir_tone, lit[1], VC_CORAL);
        draw_card(6,  70, 112, 59, "K3", "STRINGS",   b2, edit_p.str_lvl, lit[2], VC_EMERALD);
        draw_card(122,70, 112, 59, "K4", "VOICE",     VMODE_STR[edit_p.voice_mode], (int32_t)edit_p.voice_mode * 50, lit[3], VC_CYAN);
    } else if (ui.page == PG_ENV) {
        s_int(edit_p.amp_atk, b0);
        s_int(edit_p.amp_rel, b1);
        s_int(edit_p.vib_depth, b2);
        s_int(edit_p.glide, b3);
        draw_card(6,   6, 112, 59, "K1", "ATTACK",   b0, edit_p.amp_atk, lit[0], VC_SKY);
        draw_card(122, 6, 112, 59, "K2", "RELEASE",  b1, edit_p.amp_rel, lit[1], VC_SKY);
        draw_card(6,  70, 112, 59, "K3", "VIB DPTH", b2, edit_p.vib_depth, lit[2], VC_AMBER);
        draw_card(122,70, 112, 59, "K4", "GLIDE",    b3, edit_p.glide, lit[3], VC_EMERALD);
    } else if (ui.page == PG_FX) {
        s_int(edit_p.dly_mix, b1);
        s_int(edit_p.rev_mix, b2);
        s_int(edit_p.rev_size, b3);
        draw_card(6,   6, 112, 59, "K1", "ENSEMBLE", ENS_STR[edit_p.ensemble], (int32_t)edit_p.ensemble * 50, lit[0], VC_EMERALD);
        draw_card(122, 6, 112, 59, "K2", "DELAY",    b1, edit_p.dly_mix, lit[1], VC_SKY);
        draw_card(6,  70, 112, 59, "K3", "REVERB",   b2, edit_p.rev_mix, lit[2], VC_CYAN);
        draw_card(122,70, 112, 59, "K4", "REV SIZE", b3, edit_p.rev_size, lit[3], VC_CYAN);
    } else if (ui.page == PG_LFO) {
        s_int(edit_p.vib_rate, b0);
        s_int(edit_p.vib_depth, b1);
        s_int(edit_p.vib_delay, b2);
        s_int(edit_p.spread, b3);
        draw_card(6,   6, 112, 59, "K1", "VIB RATE", b0, edit_p.vib_rate, lit[0], VC_AMBER);
        draw_card(122, 6, 112, 59, "K2", "VIB DPTH", b1, edit_p.vib_depth, lit[1], VC_CORAL);
        draw_card(6,  70, 112, 59, "K3", "VIB DLY",  b2, edit_p.vib_delay, lit[2], VC_SKY);
        draw_card(122,70, 112, 59, "K4", "SPREAD",   b3, edit_p.spread, lit[3], VC_EMERALD);
    } else {
        if (set.midi_ch == 0u) s_copy(b0, "OMNI", 8u); else s_int(set.midi_ch, b0);
        s_int(set.bend_range, b2); s_cat(b2, " ST");
        draw_card(6,   6, 112, 59, "K1", "MIDI CH",  b0, (int32_t)set.midi_ch * 6, lit[0], VC_CYAN);
        draw_card(122, 6, 112, 59, "K2", "VEL CRV",  VCURVE_STR[set.vel_curve], (int32_t)set.vel_curve * 50, lit[1], VC_AMBER);
        draw_card(6,  70, 112, 59, "K3", "BEND RNG", b2, (int32_t)set.bend_range * 8, lit[2], VC_SKY);
        draw_card(122,70, 112, 59, "K4", "PRESSURE", PRS_STR[set.prs_dest], (int32_t)set.prs_dest * 33, lit[3], VC_CORAL);
    }
    cv_blit(0, 50);

    /* ===== BOTTOM TAB BAR + KEYBOARD + TELEMETRY (240 x 54, y=186) ===== */
    cv_begin(240, 54, VC_BG);
    cv_rect(0, 0, 240, 1, VC_BORDER);
    {
        static const char *const TABS[5] = { "HOME", "EDIT:VOC", "SEL:CAR", "ENV:MOD", "FX:ENS" };
        static const uint16_t TCOL[5]    = { VC_CYAN, VC_CYAN, VC_AMBER, VC_SKY, VC_EMERALD };
        int active_tab = (ui.page == PG_HOME) ? 0
                       : (ui.page == PG_VOC1 || ui.page == PG_VOC2) ? 1
                       : (ui.page == PG_CAR1 || ui.page == PG_CAR2) ? 2
                       : (ui.page == PG_ENV) ? 3
                       : (ui.page == PG_FX)  ? 4 : -1;
        for (i = 0; i < 5u; i++) {
            int32_t tx = 4 + (int32_t)i * 47;
            int on = ((int)i == active_tab);
            cv_rect(tx, 3, 44, 16, on ? TCOL[i] : VC_CARD);
            cv_rect(tx, 3, 44, 2,  TCOL[i]);
            cv_text(tx + (44 - text_w(&FONT_T, TABS[i])) / 2, 6, &FONT_T, TABS[i], on ? C_BLACK : VC_CREAM);
        }
    }

    {
        static const uint8_t WK[16] = PLAT_WHITE_KEYS;
        static const uint8_t BK[11] = PLAT_BLACK_KEYS;
        static const uint8_t AT[11] = { 0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14 };
        for (i = 0; i < 16u; i++) {
            int on = (ui.keys >> WK[i]) & 1u;
            cv_rect(8 + (int32_t)i * 14, 27, 12, 9, on ? VC_CYAN : VC_CARD);
        }
        for (i = 0; i < 11u; i++) {
            int on = (ui.keys >> BK[i]) & 1u;
            cv_rect(8 + (int32_t)AT[i] * 14 + 8, 22, 10, 6, on ? VC_CORAL : VC_BORDER);
        }
    }

    cv_text(6, 40, &FONT_XS, "OCT", VC_MUTED);
    s_signed(set.octave, b0);
    cv_text(30, 40, &FONT_XS, b0, VC_CYAN);

    cv_text(58, 40, &FONT_XS, VMODE_STR[edit_p.voice_mode], VC_AMBER);

    cv_text(116, 40, &FONT_XS, "CPU", VC_MUTED);
    s_int((int32_t)ui.cpu_pct, b1); s_cat(b1, "%");
    cv_text(140, 40, &FONT_XS, b1, ui.cpu_pct > 75u ? VC_CORAL : VC_EMERALD);

    cv_text(178, 40, &FONT_XS, "VOL", VC_MUTED);
    s_int((int32_t)(plat_master() * 100u / 4096u), b2); s_cat(b2, "%");
    cv_text(204, 40, &FONT_XS, b2, VC_CREAM);
    cv_blit(0, 186);
}

void app_ui_init(void)
{
    touch_on(1);
    lcd_fill(0, 0, 240, 240, VC_BG);
    ui.redraw = 1u;
}

void app_frame(void)
{
    static uint32_t last_pct, last_ble, last_midi, last_anim_t;
    uint32_t i, now = plat_ms(), pct = plat_master() * 100u / 4096u;
    uint32_t ble_st = (uint32_t)plat_ble_connected();

    input();
    speak();

    for (i = 0; i < 4u; i++) {
        if (ui.turned_at[i] && now - ui.turned_at[i] >= 450u) {
            ui.turned_at[i] = 0u;
            ui.redraw = 1u;
        }
    }

    if (now - last_anim_t >= 66u) {
        last_anim_t = now;
        ui.cpu_pct = plat_cpu_pct();
        if (ui.page == PG_HOME || ui.page == PG_VOC1 || ui.page == PG_VOC2 || voco_dsp_demo_running())
            ui.redraw = 1u;
    }

    if (midi_rx_cnt != last_midi || pct != last_pct || ble_st != last_ble
        || (ui.msg_until && now >= ui.msg_until)) {
        last_midi = midi_rx_cnt;
        last_pct = pct;
        last_ble = ble_st;
        if (now >= ui.msg_until) ui.msg_until = 0u;
        ui.redraw = 1u;
    }

    if (ui.redraw) {
        ui.redraw = 0u;
        draw();
    }
}

int app_file_busy(void) { return voco_dsp_demo_running(); }

void app_file_changed(uint32_t obj)
{
    if (obj == OBJ_SETTINGS || obj == OBJ_USER_A || obj == OBJ_USER_B) {
        store_load_all();
        voco_dsp_set_global(set.bend_range, set.vel_curve, set.prs_dest);
        load_slot(set.slot);
    }
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    voco_meter_t m;
    voco_dsp_get_meter(&m);
    if (!strcmp(what, "slot"))         *got = (int)set.slot;
    else if (!strcmp(what, "page"))    *got = (int)ui.page;
    else if (!strcmp(what, "voices"))  *got = (int)m.active_count;
    else if (!strcmp(what, "usb_in"))  *got = (int)m.usb_active;
    else if (!strcmp(what, "frozen"))  *got = (int)m.frozen;
    else if (!strcmp(what, "shift"))   *got = (int)edit_p.formant_shift;
    else if (!strcmp(what, "choir"))   *got = (int)edit_p.choir_lvl;
    else if (!strcmp(what, "dirty"))   *got = (int)dirty;
    else if (!strcmp(what, "demo"))    *got = voco_dsp_demo_running();
    else if (!strcmp(what, "savemode"))*got = (int)save_mode;
    else return 0;
    return 1;
}
#endif
