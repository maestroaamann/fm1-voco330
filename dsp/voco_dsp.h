/* SPDX-License-Identifier: MPL-2.0 */
/* VOCO-330 DSP interface:
 *   - Real-time 16-Band Analog Vocoder (USB Audio In + Built-In Talking/Rhythmic Modulator)
 *   - Live Formant Shift (-12..+12), Envelope Release, Sibilance Consonant Bypass, Spectrum Freeze
 *   - Roland VP-330 6-Voice Carrier + Human Voice Choir (Male 8' / Female 4') + Strings
 *   - Authentic VP-330 Dual-LFO BBD Ensemble Chorus + Stereo Delay + Velvet Hall Reverb
 *   - 32 Factory Presets (P00..P31) + 64 Saveable User Slots (U00..U63) */
#pragma once
#include <stdint.h>

#define VOCO_VOICES    6u
#define VOCO_BANDS     16u
#define VOCO_NFACTORY  32u
#define VOCO_NUSER     64u

/* Modulator source modes */
enum {
    VOCO_SRC_AUTO = 0,          /* Auto: live USB Audio In when active, else Internal Phrase */
    VOCO_SRC_USB,               /* Force live USB Audio In only */
    VOCO_SRC_INT                /* Force Internal Talking/Beat Modulator */
};

/* Built-in standalone modulator phrases (when USB Audio In is idle or INT selected) */
enum {
    VOCO_PHR_VOWELS = 0,        /* Smooth A-E-I-O-U vocal formant sweep */
    VOCO_PHR_ROBOT,             /* Classic Kraftwerk robotic syllable pulse */
    VOCO_PHR_DAFT,              /* Funky 16th-note talkbox rhythm */
    VOCO_PHR_BEAT,              /* Synthesized kick/snare/hat breakbeat modulator! */
    VOCO_PHR_CHOIR,             /* Slow breathing cathedral vowels */
    VOCO_PHR_WHISPER            /* Sibilant airy consonant/breath cadence */
};

/* Carrier wave flavors */
enum {
    VOCO_CAR_SAW = 0,           /* Rich classic sawtooth buzz */
    VOCO_CAR_PWM,               /* Hollow modulated pulse wave */
    VOCO_CAR_SUPER,             /* Thick detuned dual saw stack */
    VOCO_CAR_BUZZ               /* Bright harmonically rich nasal buzz (VP-330 vocal!) */
};

/* Ensemble chorus modes */
enum {
    VOCO_ENS_OFF = 0,
    VOCO_ENS_I,                 /* Classic VP-330 Ensemble I */
    VOCO_ENS_II                 /* Ultra-wide lush Ensemble II */
};

/* Preset record: 48 bytes exact */
typedef struct {
    char    name[12];           /* 11 ASCII chars + NUL */
    /* Three iconic Roland VP-330 Section Mixers */
    uint8_t voco_lvl;           /* 0..100 16-Band Vocoder level */
    uint8_t choir_lvl;          /* 0..100 VP-330 Human Voice Choir level */
    uint8_t str_lvl;            /* 0..100 VP-330 String Machine level */
    uint8_t choir_tone;         /* 0..100 0=Male 8' -> 50=Mixed -> 100=Female 4' */
    /* 16-Band Vocoder Engine */
    uint8_t mod_src;            /* VOCO_SRC_* (0..2) */
    uint8_t int_phrase;         /* VOCO_PHR_* (0..5) */
    uint8_t int_rate;           /* 0..100 internal phrase tempo/speed */
    int8_t  formant_shift;      /* -12 .. +12 synthesis band formant shift */
    uint8_t band_q;             /* 0..100 filter selectivity / sharpness */
    uint8_t env_rel;            /* 0..100 vocoder envelope smoothness/release */
    uint8_t sibilance;          /* 0..100 consonant/sibilance high-pass injection */
    uint8_t dry_mod;            /* 0..100 optional direct modulator blend */
    /* Carrier Synth */
    uint8_t car_wave;           /* VOCO_CAR_* (0..3) */
    uint8_t sub_lvl;            /* 0..100 -1 octave sub carrier */
    uint8_t detune;             /* 0..100 carrier & string detune */
    uint8_t car_bright;         /* 0..100 carrier brightness tilt */
    /* Envelopes & Vibrato */
    uint8_t amp_atk;            /* 0..100 */
    uint8_t amp_rel;            /* 0..100 */
    uint8_t vib_rate;           /* 0..100 */
    uint8_t vib_depth;          /* 0..100 */
    uint8_t vib_delay;          /* 0..100 */
    uint8_t glide;              /* 0..100 */
    uint8_t voice_mode;         /* 0=POLY6, 1=UNI3, 2=MONO */
    /* VP-330 Lush FX */
    uint8_t ensemble;           /* VOCO_ENS_* (0..2) */
    uint8_t dly_mix;            /* 0..100 */
    uint8_t dly_time;           /* 0..100 */
    uint8_t rev_mix;            /* 0..100 */
    uint8_t rev_size;           /* 0..100 */
    uint8_t spread;             /* 0..100 */
    uint8_t rsv[7];
} voco_preset_t;

_Static_assert(sizeof(voco_preset_t) == 48u, "voco_preset_t size check");

/* Live 16-band spectrum & USB-input telemetry for UI */
typedef struct {
    uint8_t active_count;       /* 0..6 active carrier voices */
    uint8_t usb_active;         /* 1 when live USB Audio In signal detected */
    uint8_t frozen;             /* 1 when 16-band spectrum is frozen */
    uint8_t mod_peak;           /* 0..255 input modulator meter */
    uint8_t band_env[VOCO_BANDS]; /* 0..255 live 16-band bar heights! */
} voco_meter_t;

void voco_dsp_init(void);
void voco_dsp_set_preset(const voco_preset_t *p);
void voco_dsp_set_global(uint8_t bend_range, uint8_t vel_curve, uint8_t prs_dest);
void voco_dsp_set_freeze(int on);
int  voco_dsp_frozen(void);
void voco_dsp_note_on(int32_t note, uint8_t vel);
void voco_dsp_note_off(int32_t note);
void voco_dsp_poly_pressure(int32_t note, uint8_t prs);
void voco_dsp_channel_pressure(uint8_t prs);
void voco_dsp_pitch_bend(int32_t bend14);
void voco_dsp_mod_wheel(uint8_t val);
void voco_dsp_sustain(uint8_t down);
void voco_dsp_all_notes_off(void);
void voco_dsp_panic(void);
void voco_dsp_demo_toggle(int on);
int  voco_dsp_demo_running(void);
void voco_dsp_render(int32_t *lr, const int32_t *usb_in, uint32_t n, uint32_t master_q12);
void voco_dsp_get_meter(voco_meter_t *m);
