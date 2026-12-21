# VOCO-330 — Real-Time 16-Band USB Audio-In Vocoder & Roland VP-330 Synth for M-VAVE FM-1

**VOCO-330** turns the **M-VAVE FM-1** into a real-time **16-band analog-style Vocoder** using the FM-1's **USB Audio In** (`APP_USB_ROUTE`), paired with a classic 1979 **Roland VP-330 Human Voice Choir**, **String Machine**, and **3-Phase BBD Ensemble Chorus** — plus a built-in standalone talking/beat modulator so it works anywhere even on battery!

## Screenshots

| Home & Live 16-Band Spectrum | One-Tap Spectrum Freeze | Vocoder & Formant Shift | Save User Patch (`U00..U63`) |
| :---: | :---: | :---: | :---: |
| ![Home](docs/img/screen-home.png) | ![Freeze](docs/img/screen-freeze.png) | ![Vocoder](docs/img/screen-voco.png) | ![Save](docs/img/screen-save.png) |

## Features

- **Real-Time 16-Band Analog Vocoder (`110 Hz – 7.6 kHz`)**:
  - **Live USB Audio In (`AUTO` / `USB IN`)**: Plug the FM-1 into your computer, phone, or DAW over USB-C and route your microphone, vocals, or drum loops into the FM-1's USB audio output. VOCO-330 automatically detects incoming USB audio (`USB LIVE`) and vocodes it polyphonically as you play the FM-1 keyboard — while USB audio recording back to your computer captures the vocoded result!
  - **Standalone Built-In Modulator (`AUTO` / `INT PHR`)**: When no USB audio is streaming, play immediately on battery using 6 built-in talking/rhythmic modulators (*Vowels A-E-I-O-U, Kraftwerk Robot, Daft Talk, Breakbeat, Choir Swell, Whisper*).
  - **Formant Shift (`-12 .. +12 ST`)**, **Band Q Selectivity**, **Envelope Release**, **Sibilance Consonant Injector**, and **One-Tap Spectrum Freeze (`ARP` button)** — freeze any sung vowel and play it polyphonically!
- **Roland VP-330 Human Voice Choir & String Machine**:
  - **Human Voice Choir**: Parallel 3-formant choir morphing smoothly from **Male 8'** (`0`) to **Female 4'** (`100`).
  - **VP-330 Strings** + **3-Phase BBD Ensemble Chorus (`OFF` / `ENS I` / `ENS II`)** + **Stereo Ping-Pong Delay** + **Velvet Hall Reverb**.
- **96 Preset Slots**: **32 Factory ROM Presets (`P00–P31`)** + **64 Saveable User Slots (`U00–U63`)** in flash.

## Controls

| Control | Function |
| --- | --- |
| **PRESET** encoder | Browse all 96 slots (`P00..P31` Factory + `U00..U63` User) |
| **SEQ** button | Instant Bank Toggle: `PRESET (P00..P31)` ↔ `USER (U00..U63)` |
| **ALGO** encoder | Switch Modulator Source (`AUTO` / `USB IN` / `INT PHR`) |
| **ARP** button | **One-Tap 16-Band Spectrum FREEZE** (`LOCKED` / `LIVE`) |
| **HOME** (Cyan) | Live 16-Band Spectrum + `K1 Vocoder`, `K2 Formant Shift`, `K3 Choir`, `K4 Strings` |
| **EDIT** (Cyan) | Toggle `VOCO 1/2` (Source, Phrase, Rate, Shift) ↔ `VOCO 2/2` (Band Q, Env Rel, Sibilance, Dry Mod) |
| **SEL** (Amber) | Toggle `CARR 1/2` (Wave, Sub, Detune, Bright) ↔ `VP 2/2` (Choir, Male↔Fem, Strings, Voice) |
| **ENV** / **FX** / **LFO** / **GLO** | Envelopes, VP-330 Ensemble/Delay/Reverb, Vibrato, MIDI/Global |
| **PLAY** | Built-in VP-330 audition demo |
| **SAVE** | 2-step Save to User Bank (`U00..U63`) |

## Flashing & Safety

> Always back up your FM-1 flash first with **M-Flasher**. Hold **REC** while powering on to enter USB download/recovery mode, then flash `voco330-1.0.0.fwsc` (BLE + USB) or `voco330-usb-1.0.0.fwsc` (USB-only).

## License

MPL-2.0
