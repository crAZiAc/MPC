# Hoover

**crAZiAc — VST instrument for Akai MPC standalone**

The **Hoover** is the "What the..." sound from the Roland Alpha Juno — the
screaming, detuned rave stab heard all over Human Resources' *Dominator*, Joey
Beltram's *Mentasm* and the whole early-'90s hardcore/gabber canon. This is a
6-voice polyphonic recreation built from scratch (no sampled material).

## What makes a Hoover, and how it's recreated

| Ingredient | In this plugin |
|---|---|
| Thick detuned sawtooth body | a stack of **3 saws**, spread by **Detune** |
| Nasal pulse on top with PWM shimmer | **Pulse** oscillator with LFO-swept **PulseWidth** (**PWM Depth**) |
| Low-end weight | a square **Sub** oscillator one octave down |
| The signature "wail" | a smooth **Pitch Bend** sweep into every note (offset + **Bend Time**) |
| Stabs that slide into pitch | **Glide** (portamento) |
| Filter movement | resonant low-pass with its own **A/D/S/R** envelope sweep |
| The Juno "size" | a wide stereo **Chorus** |

## Playing it

Play short chord **stabs** for the classic Dominator riff, or hold notes for a
pad. Every new note starts bent away from its pitch and glides home: positive
**Pitch Bend** dives down into the note (the classic "neeeow"), negative scoops
up into it, 0 turns it off. **Bend Time** sets how slowly it lands. The mod wheel adds vibrato (**Wheel
Vib**). Pitch bend range is set by **Bend Rng**.

## Pages / parameters

- **OSC** — Saw Level, Detune, Sub Level, Pulse Lvl · PulseWidth, PWM Depth, Noise
- **PITCH** — Pitch Bend (start offset, ±semitones), Bend Time, Glide, Bend Rng
- **FILTER** — Cutoff, Reso, Env Amt (bipolar), Drive · F Attack/Decay/Sustain/Release
- **AMP** — Attack, Decay, Sustain, Release
- **OUT** — Chorus, Chr Rate, Chr Depth, Spread · LFO Rate, Vibrato, Wheel Vib, Volume

Parameter **0 is Volume** (the host nudges it harmlessly on load).

## Skin

An 80s polysynth front panel in the spirit of the Alpha Juno-2: black panel,
white silkscreen section frames, a green 16 × 2 dot-matrix LCD and LED row
showing the current page, a ribbed data dial, printed envelope and pitch-bend
diagrams, ribbed knobs and slider-cap faders. (An homage; no Roland logos or
artwork are used.) Along the bottom of every page: *"Shout out to Eric Persing,
who was the originator of the Alpha Juno sound that this is based upon."*

![skin preview](skin/preview.png)

- `skin/make_skin.py` draws everything (Pillow) into `assets/`: one background
  per page (`bg_*.png`, referenced from `ui.json`) and the knob/fader film strips.
- The film strips use the UI kit's own names and sizes (`knob_uni.png`,
  `knob_bi.png`, `fader_h_uni.png`). `build.py` copies `assets/` over the kit
  files, so `gen_ui.py`'s layout and Q-Link mapping stay exactly as generated.
- If you change pages or rows in `ui.json`, update `PAGES` in `make_skin.py` and
  run `python plugins/Hoover/skin/make_skin.py` (`--pages` also writes full-size
  previews to `build/skin-preview/`).
- The "DATA ENTRY" dial, LCD and LEDs are artwork only; they do not respond to touch.

## Built-in programs

1. **Dominator** — the classic: big dive, long sustain, wide chorus.
2. **Mentasm** — harder, shorter, more pulse and drive; metallic.
3. **Soft Hoover** — longer attack/release for held chords and pads.
4. **Deep Stab** — sub-heavy, tighter, less chorus.
5. **Rave Lead** — bright, resonant, more glide and mod-wheel vibrato for leads.

## Status / honesty

- Fully implemented: 3-saw + pulse + sub engine, PWM, pitch envelope, glide,
  resonant SVF low-pass with envelope, stereo chorus, 6-voice polyphony,
  velocity, mod wheel, pitch bend, sustain pedal.
- Not implemented: tempo-synced LFO, a second filter type, and a true supersaw
  (the stack is 3 detuned saws, which is plenty for the Hoover but not a 7-saw
  JP-8000). The chorus is a single stereo stage, not the Juno's dual-mode unit.
- CPU: modest — 5 oscillators per voice over 6 voices, with coefficient updates
  at control rate. Comfortable for several instances on MPC hardware.

## Requirements

- MPC OS **3.10.1 or later**.
- **External plugins enabled**: Preferences → Enhancements (Beta) → Enable
  Enhancements and External Plugin Support.
- This is an **instrument**, so it does **not** run on the MPC Sample (that
  device only hosts effects as Knob FX).

## Install

Copy the folder `crAZiAc - VST - Hoover/` into a `VST2 Plugins` folder on an
MPC-readable drive (internal, SD or USB), then rescan plugins on the device.

License: MIT.
