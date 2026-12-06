# 303

**crAZiAc — VST instrument for Akai MPC standalone**

**303** is an acid bass line synthesizer in the spirit of the Roland TB-303 Bass
Line: the squelching, sliding, accented bass of acid house and techno. It
emulates both halves of the original, the monophonic voice and the 16-step
pattern sequencer. It is written from scratch: no samples, and no code from
anyone else.

## The voice

| 303 section | In this plugin |
|---|---|
| VCO: saw or square | **Waveform** (Saw / Square), **Tuning** ±12 semitones |
| VCF: 4-pole (24 dB) resonant low-pass | zero-delay-feedback ladder with saturating feedback (the "squelch"): **Cutoff**, **Resonance**. Like the 303 it does not follow the keyboard. |
| MEG: filter envelope | instant attack, exponential decay: **Env Mod** sets the depth, **Decay** the length (200–2500 ms). As on the 303, turning Env Mod up also lowers the resting cutoff a little. |
| VEG: amp envelope | gate-driven: fast attack, long decay, quick release |
| Accent | louder, a stronger filter sweep and a forced short decay. **Accent** sets the amount. Accents in a row build on each other through an "accent capacitor", which gives the rising "wow" on runs of accents. |
| Slide | glides to the next note without retriggering the envelopes. **Slide Time** (default 60 ms, close to the original). |
| (extra) | **Drive**: output saturation for the distorted acid sound. **Volume**. |

## The sequencer

Every step has a **Note** (C0–C4), a **Mode** (*Note*, *Tie* to hold the previous
note longer, or *Rest*), **Accent** and **Slide**. The gate is half a step long,
except out of a Slide step or into a Tie, where it stays open: that is how
slides and ties sound on a 303.

- **Steps** 1–16 sets the pattern length. **Rate** is 1/8, 1/16, 1/16T or 1/32.
  **Swing** goes from 50 % (straight) to 75 %, the MPC way.
- **Play Mode** = **Pattern**:
  - with the MPC **playing**, the pattern locks to the song position (step 1 on
    the bar) at the project tempo;
  - with the transport **stopped**, hold a pad and the pattern runs from step 1
    for as long as you hold it;
  - the last key you press **transposes** the pattern: C3 (MIDI 60) plays it as
    programmed, so put pad notes in an MPC sequence to change key per bar.
- **Play Mode** = **MIDI**: play it like a mono synth, from pads or the MPC's own
  sequencer. The last note pressed wins. Notes that **overlap** slide, and
  velocity at or above **Acc Vel** (default 100) plays an accent.

## Writing patterns the easy way (WRITE page)

- **Step Rec**: turn it on and play pads or keys. Each note goes into the next
  step and **Rec Step** moves on, wrapping after the last step. Turning Step Rec
  on starts at step 1; turn **Rec Step** to jump to another step.
  - Hit hard (velocity at or above **Acc Vel**) for an **accent**.
  - Keep the previous pad held while you play the next one to put a **slide**
    on the previous step.
  - The **Rest** and **Tie** buttons write a rest or a tie and move on.
  - You hear each note as you enter it. The pattern does not run while Step Rec
    is on. Notes outside C0–C4 fold into that range.
- **Generate** writes a new random acid line on every press, starting from C1.
  The key you play still transposes it. Set **Scale** (Minor, Phrygian, Dorian,
  Blues, Min Penta, Chromatic), **Density** (notes vs rests), **Range** (1 or 2
  octaves), **Acc Prob** and **Slide Prob** before you press it.
- **Shift <** and **Shift >** move the whole pattern (the first **Steps** steps)
  one step left or right.

The 303 writes these into its own step parameters, so the result is saved with
the project like a hand-made pattern. If a step page does not refresh straight
away on the MPC, switch to another page and back.

## Getting the notes into an MPC sequence

A plugin cannot send MIDI to the MPC, so the 303 cannot record its notes into an
MPC track itself. Two ways around that:

- **MPC 3.11 Pitch to MIDI** (beta): the 303 is monophonic, which is what Pitch
  to MIDI handles. Resample the 303's audio and transcribe the sample to MIDI
  (or use realtime Pitch to MIDI, if your MPC can route the track's audio into
  it). For the cleanest pitch detection, transcribe with low Resonance and Drive.
  Accents and slides come out as velocity and timing at best, not as exact 303
  steps.
- **Play it from the MPC instead**: write the line in an MPC sequence in MIDI
  mode (overlap = slide, velocity at or above Acc Vel = accent).

Programming tip: put Accent on the first step of a group and Slide on the step
*before* the note you want to glide into. A Rest straight after a Slide step
cuts the slide short.

## Pages

- **VOICE**: Cutoff, Resonance, Env Mod, Decay · Tuning, Waveform, Accent, Volume · Drive, Slide Time, Acc Vel
- **SEQ**: Play Mode, Steps, Rate, Swing
- **WRITE**: Step Rec, Rec Step, Rest, Tie · Generate, Scale, Density, Range · Acc Prob, Slide Prob, Shift <, Shift >
- **1-4**, **5-8**, **9-12**, **13-16**: one row per step: Note, Mode, Accent, Slide

Parameter **0 is Volume** (the host nudges it harmlessly on load). The 16 steps
are ordinary plugin parameters, so a pattern is saved with your MPC project and
can be automated.

## Skin

A silver, 80s bass-box front panel: brushed-aluminium panel, black silkscreen
section frames, black knobs with a white pointer, light-grey step keys with a red
LED, and a dark lower band with the name and the page's step numbers. (An homage;
no Roland logos or artwork are used.)

![skin preview](skin/preview.png)

- `skin/make_skin.py` draws everything (Pillow) into `assets/`: one background
  per page (`bg_*.png`, referenced from `ui.json`) and the knob, segment-switch
  and toggle film strips under the UI kit's own names, which `build.py` copies
  over the kit files. The layout and Q-Link mapping stay exactly as `gen_ui.py`
  generates them.
- The switch keys and their captions (MIDI / Pattern, Saw / Square, the rates,
  Note / Tie / Rest) are painted into the backgrounds, and the `seg*` images only
  add the LED and the pressed shading. The MPC does not show the caption labels
  that `gen_ui.py` places over segment buttons.
- If you change pages or rows in `ui.json`, update `PAGES` in `make_skin.py` and
  run `python plugins/303/skin/make_skin.py` (`--pages` also writes full-size
  previews to `build/skin-preview/`).

## Built-in programs

Each program is a sound plus a pattern.

1. **Squelch**: the default: saw, high resonance, an accented, sliding line.
2. **Rubber Bass**: square, low resonance, short decay; a bouncy, dry bass.
3. **Acid Scream**: very high resonance, strong accent and drive.
4. **Slide Away**: long decay, slides all over the place.
5. **Hypno 8ths**: square, 8 steps at 1/8: a hypnotic loop.
6. **Init Pattern**: sixteen plain C1 notes, a clean start for your own pattern.

Style programs: original patterns written in the spirit of famous acid players.
They are not transcriptions of their records, and the artists have nothing to do
with this plugin.

7. **Wink Rise**: Josh Wink style. One note hammered in 16ths with the resonance
   near self-oscillation and a long decay. Ride **Cutoff** and **Env Mod** for
   the slow, screaming build.
8. **Wink Bounce**: Josh Wink style, the playful side: square wave, swung,
   syncopated octave jumps.
9. **Beltram Drive**: Joey Beltram style. Hard, heavily driven, almost one
   note, with accents doing the work.
10. **Beltram Rush**: Joey Beltram style. Relentless 16ths with a dark
    Phrygian flat second, octave jumps and drive.
11. **Chicago Jack**: classic late-80s Chicago acid. Loose swing, long slides
    and ties.
12. **Triplet Acid**: a 12-step 1/16T loop that rolls against the beat.

## Status / honesty

- Implemented: the full voice (VCO, ladder VCF with envelope, VEG, accent with
  build-up, slide), drive, the 16-step sequencer with note / tie / rest, accent,
  slide, length, rate, swing, transport sync, hold-to-play and key transpose,
  MIDI mode with overlap slide and velocity accent, step recording from pads
  or keys, a random pattern generator and pattern shift.
- Different from a real TB-303: the original's step-entry workflow (pitch mode
  and time mode, tap-write) is replaced by one page of four controls per step.
  There is one pattern per program, not banks of patterns, and no pattern
  chaining (use MPC programs or automation for that). The filter is a ladder
  model tuned by ear: close to the character, not a component-level circuit
  model of the 303's diode ladder.
- With the transport running in Pattern mode, the sequencer keeps playing after
  an all-notes-off message. This is on purpose: it follows the song, like a
  synced drum machine. It stops when the transport stops.
- CPU: low. One oscillator and one 4-pole filter, with coefficients updated
  every 8 samples. Many instances are fine on MPC hardware.

## Requirements

- MPC OS **3.10.1 or later**.
- **External plugins enabled**: Preferences → Enhancements (Beta) → Enable
  Enhancements and External Plugin Support.
- This is an **instrument**, so it does **not** run on the MPC Sample (that
  device only hosts effects as Knob FX).

## Install

Copy the folder `crAZiAc - VST - 303/` into a `VST2 Plugins` folder on an
MPC-readable drive (internal, SD or USB), then restart the MPC so it rescans
its plugins.

License: MIT.
