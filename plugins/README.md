# crAZiAc MPC plugins

VST2 plugins for Akai MPC standalone hardware, made with the MPC Plugin SDK that
this repository is built on.

| Plugin | Kind | What it is |
|---|---|---|
| [Hoover](Hoover/) | Instrument | The Roland Alpha Juno "What the..." rave Hoover (*Dominator*, *Mentasm*): detuned saw stack, PWM pulse, sub, pitch bend into every note, glide, resonant filter, stereo chorus. 5 presets. |
| [303](303/) | Instrument | A Roland TB-303 style acid bass line: saw/square VCO, squelchy 4-pole ladder filter, env mod, decay, accent (that builds up), slide, drive, plus a 16-step sequencer (note / tie / rest, accent, slide) synced to the MPC transport, or play it from pads. Step recording from pads, random pattern generator. Silver panel skin. 12 presets, including Josh Wink and Joey Beltram style patterns. |

## Making a new plugin

The easy way: open this repository in Claude Code and describe the plugin, for
example *"make an insert effect: a tape-style saturator with wow and flutter"* or
*"make an instrument: an 808-style kick and bass"*. The `mpc-plugin-new` skill
scaffolds it here, writes the code and UI, builds it and runs the tests. The
manufacturer is set to **crAZiAc** automatically (see `CLAUDE.md`).

By hand:

```
python tools/new_plugin.py "My Effect" --vendor "crAZiAc" --kind effect       # an insert effect
python tools/new_plugin.py "My Synth"  --vendor "crAZiAc" --kind instrument   # an instrument
python tools/build.py plugins/<Name>
```

- **Effects** (inserts) process a track's audio and receive no MIDI. They also run
  on the MPC Sample as Knob FX (3 knobs + 3 SHIFT knobs, set in `plugin.json`).
- **Instruments** make sound from MIDI notes; synths, drum machines, sequencers and
  arpeggiators that make their own sound are all instruments. They do not run on
  the MPC Sample.

The SDK docs are in [../docs](../docs) and the worked examples in
[../examples](../examples).

## Testing and installing

```
python tools/build.py plugins/Hoover                       # 32-bit + 64-bit ARM + a desktop test build
.sdk-tools/host_sim plugins/Hoover/build/native/hoover.dll test --wav plugins/Hoover/build/test.wav
python tools/mpc_remote.py <MPC IP address> update plugins/Hoover --drive <n>
python tools/package.py plugins/Hoover                     # a zip with install instructions
```

The installable folder is `plugins/<Name>/build/crAZiAc - VST - <Name>/`: copy it
into a `VST2 Plugins` folder on a drive the MPC can read and restart the MPC so it
rescans. The MPC needs MPC OS **3.10.1 or later** with **External Plugin Support**
on (Preferences → Enhancements (Beta) → Enable Enhancements and External Plugin
Support). `build/` folders are not committed.

## Getting SDK updates from inMusic

```
git remote add upstream https://github.com/inmusic-software/mpc-plugin-builder-sdk.git
git pull upstream main
```

## Licence

The plugins in this folder are MIT licensed by crAZiAc (see [LICENSE](LICENSE)).
The SDK around them is MIT licensed by inMusic Brands, Inc. (see [../LICENSE](../LICENSE)).
