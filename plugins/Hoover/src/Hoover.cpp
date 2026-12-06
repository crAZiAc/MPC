// Hoover.cpp - the Roland Alpha Juno "What the..." Hoover sound, for the MPC.
//
// SPDX-License-Identifier: MIT
//
// The Hoover (made famous by Human Resources' "Dominator", Joey Beltram's
// "Mentasm", and most of early-'90s rave) is the Alpha Juno-2 factory patch
// "What the...". Its character comes from a handful of things, all recreated here:
//
//   * a thick, detuned sawtooth stack (the Juno DCO's saw plus chorus shimmer),
//   * a pulse wave with slowly swept pulse width (PWM) sitting on top,
//   * a sub-oscillator an octave down for weight,
//   * a smooth PITCH-BEND sweep into every note - the signature Hoover wail
//     (it starts at an offset and glides to the played pitch, like a bend),
//   * portamento (glide) so stabs slide into pitch,
//   * a resonant low-pass filter with its own envelope sweep,
//   * and a wide stereo chorus (the Juno's built-in chorus) for the size.
//
// Signal path per voice:
//   3 detuned saws + PWM pulse + sub square (+ a touch of noise)
//     -> resonant SVF low-pass (cutoff + filter-envelope + drive)
//     -> amp ADSR * velocity
//   all voices summed (mono) -> stereo chorus -> master volume -> L / R.
//
// Pitch per voice = glide(note) + pitch-bend sweep + LFO vibrato.
//
// Realtime rules: no allocation / locks / I/O in process(); block size is a
// maximum; parameter 0 (Volume) is harmless and side-effect free.

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/oscillator.h"
#include "dsp/svf.h"
#include "dsp/adsr.h"
#include "dsp/lfo.h"
#include "dsp/smoother.h"
#include "dsp/voice.h"
#include "dsp/delay_line.h"
#include "dsp/noise.h"
#include "dsp/midi_cc.h"

using namespace mpc::dsp;

class Hoover : public mpc::Plugin
{
public:
    // One enum entry per parameter, in the order they are added below.
    // Parameter order and ids are PERMANENT once shipped: only ever append.
    // Parameter 0 (kVolume) is nudged by the host on every load - keep it harmless.
    enum Params
    {
        kVolume = 0,
        // Oscillators
        kSawLevel, kDetune, kSubLevel, kPulseLvl,
        kPulseWidth, kPwmDepth, kNoise,
        // Pitch gesture (the wail)
        kPitchEnv, kPitchTime, kGlide, kBendRange,
        // Filter + filter envelope
        kCutoff, kReso, kEnvAmount, kDrive,
        kFAttack, kFDecay, kFSustain, kFRelease,
        // Amp envelope
        kAttack, kDecay, kSustain, kRelease,
        // Chorus + stereo
        kChorus, kChorusRate, kChorusDepth, kSpread,
        // LFO / vibrato
        kLfoRate, kVibDepth, kWheelVib,
        kNumParams
    };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name         = "Hoover";
        i.vendor       = "crAZiAc";                    // must match plugin.json "manufacturer"
        i.uniqueId     = MPC_FOURCC('C', 'O', 'H', 'n'); // must match plugin.json "uid"
        i.version      = 1000;                          // 1.0.0.0
        i.isInstrument = true;
        i.numInputs    = 0;
        i.numOutputs   = 2;
        i.tailSamples  = 0;                             // chorus tail is short; voices decide silence
        return i;
    }

    Hoover() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;

        // --- Output ---------------------------------------------------------
        addParam(floatParam("volume",  "Volume",     -40.0f, 6.0f,  -7.0f, "dB", 1));

        // --- Oscillators ----------------------------------------------------
        addParam(floatParam("sawlvl",   "Saw Level",   0.0f, 100.0f, 100.0f, "%", 0));
        addParam(floatParam("detune",   "Detune",      0.0f, 100.0f,  55.0f, "%", 0));
        addParam(floatParam("sublvl",   "Sub Level",   0.0f, 100.0f,  45.0f, "%", 0));
        addParam(floatParam("pulselvl", "Pulse Lvl",   0.0f, 100.0f,  70.0f, "%", 0));
        addParam(floatParam("pw",       "PulseWidth",  5.0f,  95.0f,  32.0f, "%", 0));
        addParam(floatParam("pwm",      "PWM Depth",   0.0f, 100.0f,  28.0f, "%", 0));
        addParam(floatParam("noise",    "Noise",       0.0f, 100.0f,   6.0f, "%", 0));

        // --- Pitch gesture --------------------------------------------------
        // ids "pitchenv"/"pitchtime" are permanent; only the on-screen names changed.
        // Pitch Bend: semitones the note starts away from its pitch (+ = dive down
        // into the note, - = scoop up into it). Bend Time: how long the sweep takes.
        addParam(floatParam("pitchenv", "Pitch Bend", -24.0f, 24.0f,  12.0f, "st", 1));
        addParam(logParam  ("pitchtime","Bend Time",   2.0f, 2000.0f, 160.0f, "ms", 0));
        addParam(floatParam("glide",    "Glide",       0.0f, 1000.0f, 45.0f, "ms", 0, 0.5f));
        addParam(intParam  ("bend",     "Bend Rng",    0, 24, 2, "st"));

        // --- Filter ---------------------------------------------------------
        addParam(logParam  ("cutoff",   "Cutoff",     40.0f, 18000.0f, 2200.0f, "Hz", 0));
        addParam(floatParam("reso",     "Reso",        0.0f, 100.0f,  38.0f, "%", 0));
        addParam(floatParam("envamt",   "Env Amt",  -100.0f, 100.0f,  58.0f, "%", 0));
        addParam(floatParam("drive",    "Drive",       0.0f, 100.0f,  22.0f, "%", 0));
        addParam(logParam  ("fatk",     "F Attack",    1.0f, 5000.0f,   4.0f, "ms", 0));
        addParam(logParam  ("fdec",     "F Decay",     1.0f, 5000.0f, 650.0f, "ms", 0));
        addParam(floatParam("fsus",     "F Sustain",   0.0f, 100.0f,  38.0f, "%", 0));
        addParam(logParam  ("frel",     "F Release",   1.0f, 5000.0f, 420.0f, "ms", 0));

        // --- Amp envelope ---------------------------------------------------
        addParam(logParam  ("atk",      "Attack",      1.0f, 5000.0f,   6.0f, "ms", 0));
        addParam(logParam  ("dec",      "Decay",       1.0f, 5000.0f,1400.0f, "ms", 0));
        addParam(floatParam("sus",      "Sustain",     0.0f, 100.0f,  85.0f, "%", 0));
        addParam(logParam  ("rel",      "Release",     1.0f, 5000.0f, 380.0f, "ms", 0));

        // --- Chorus / stereo ------------------------------------------------
        addParam(floatParam("chorus",   "Chorus",      0.0f, 100.0f,  75.0f, "%", 0));
        addParam(logParam  ("chrate",   "Chr Rate",    0.05f, 8.0f,   0.7f, "Hz", 2));
        addParam(floatParam("chdepth",  "Chr Depth",   0.0f, 100.0f,  60.0f, "%", 0));
        addParam(floatParam("spread",   "Spread",      0.0f, 100.0f,  80.0f, "%", 0));

        // --- LFO / vibrato --------------------------------------------------
        addParam(logParam  ("lforate",  "LFO Rate",    0.05f, 12.0f,  5.4f, "Hz", 2));
        addParam(floatParam("vibdepth", "Vibrato",     0.0f, 12.0f,   0.0f, "st", 2, 0.5f));
        addParam(floatParam("wheelvib", "Wheel Vib",   0.0f, 12.0f,   0.4f, "st", 2, 0.5f));

        if (numParams() != kNumParams)
            mpc::log("Hoover: parameter count mismatch (%d vs %d)", numParams(), (int)kNumParams);

        // Built-in programs. Start from the defaults, override a few values.
        auto program = [this](const char* name, std::initializer_list<std::pair<int, float>> overrides)
        {
            std::vector<float> v((size_t)numParams());
            for (int i = 0; i < numParams(); ++i) v[(size_t)i] = param(i).def;
            for (const auto& o : overrides) v[(size_t)o.first] = o.second;
            addProgram(name, std::move(v));
        };
        // The classic: thick detune, big dive, long sustain, wide chorus.
        program("Dominator", {});
        // Beltram-style Mentasm: harder, shorter, more pulse and drive, metallic.
        program("Mentasm", {{kDetune, 70}, {kPulseLvl, 85}, {kPwmDepth, 40}, {kSubLevel, 30},
                            {kPitchEnv, 10}, {kPitchTime, 90}, {kCutoff, 3200}, {kReso, 55},
                            {kEnvAmount, 70}, {kDrive, 45}, {kFDecay, 300}, {kFSustain, 25},
                            {kDecay, 700}, {kSustain, 75}, {kRelease, 250}, {kChorus, 85}});
        // A longer, held pad-hoover for chords.
        program("Soft Hoover", {{kDetune, 45}, {kPulseLvl, 55}, {kPwmDepth, 35}, {kPitchEnv, 7},
                                {kPitchTime, 240}, {kGlide, 20}, {kCutoff, 1700}, {kReso, 25},
                                {kEnvAmount, 40}, {kDrive, 10}, {kFAttack, 180}, {kFDecay, 1400},
                                {kFSustain, 55}, {kAttack, 60}, {kSustain, 90}, {kRelease, 900},
                                {kChorus, 90}, {kChorusRate, 0.4f}});
        // Deep sub-heavy stab, less chorus, tight.
        program("Deep Stab", {{kDetune, 60}, {kSubLevel, 80}, {kPulseLvl, 60}, {kPitchEnv, 14},
                              {kPitchTime, 120}, {kGlide, 60}, {kCutoff, 1500}, {kReso, 45},
                              {kEnvAmount, 65}, {kDrive, 35}, {kFDecay, 450}, {kFSustain, 20},
                              {kDecay, 900}, {kSustain, 60}, {kRelease, 200}, {kChorus, 55}, {kSpread, 60}});
        // Screaming lead-hoover: big up-dive feel via glide, bright, resonant.
        program("Rave Lead", {{kDetune, 65}, {kPulseLvl, 75}, {kPwmDepth, 45}, {kPitchEnv, 18},
                              {kPitchTime, 140}, {kGlide, 120}, {kCutoff, 4200}, {kReso, 50},
                              {kEnvAmount, 50}, {kDrive, 30}, {kFDecay, 800}, {kFSustain, 55},
                              {kDecay, 1600}, {kSustain, 88}, {kRelease, 350}, {kChorus, 80},
                              {kVibDepth, 0.25f}, {kWheelVib, 1.5f}});
    }

    // ----- lifecycle --------------------------------------------------------
    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        for (auto& v : voices_)
        {
            v.saw1.setSampleRate(sampleRate); v.saw2.setSampleRate(sampleRate); v.saw3.setSampleRate(sampleRate);
            v.pulse.setSampleRate(sampleRate); v.sub.setSampleRate(sampleRate);
            v.saw1.setWave(Wave::Saw); v.saw2.setWave(Wave::Saw); v.saw3.setWave(Wave::Saw);
            v.pulse.setWave(Wave::Square); v.sub.setWave(Wave::Square);
            v.sub.setPulseWidth(0.5f);
            v.filter.setSampleRate(sampleRate);
            v.ampEnv.setSampleRate(sampleRate);
            v.filtEnv.setSampleRate(sampleRate);
            v.pitchBend.setTime(get(kPitchTime), sampleRate);
            v.pitchBend.snap(0.0f);
        }
        lfo_.setSampleRate(sampleRate);
        controllers_.prepare(sampleRate, 12.0f);

        // Chorus: up to ~40 ms of modulated delay per side.
        const int maxDelay = (int)(sampleRate * 0.05) + 2;
        chorusL_.prepare(maxDelay);
        chorusR_.prepare(maxDelay);
        chorusPhase_ = 0.0f;

        volume_.setTime(12.0f, sampleRate);
        volume_.snap(dbToGain(get(kVolume)));
        reset();
    }

    void reset() override
    {
        for (auto& v : voices_)
        {
            v.ampEnv.reset(); v.filtEnv.reset(); v.pitchBend.snap(0.0f);
            v.filter.reset(); v.note = -1;
        }
        alloc_.reset();
        lfo_.reset();
        controllers_.reset();
        chorusL_.reset(); chorusR_.reset();
        chorusPhase_ = 0.0f;
        volume_.snap(dbToGain(get(kVolume)));
    }

    // ----- audio ------------------------------------------------------------
    void process(mpc::ProcessContext& ctx) override
    {
        updateBlockSettings(ctx);

        // Render the mono voice sum into outputs[0], splitting the block at MIDI offsets.
        int pos = 0;
        for (int e = 0; e < ctx.numMidiEvents; ++e)
        {
            const mpc::MidiEvent& ev = ctx.midi[e];
            if (ev.sampleOffset > pos) { renderVoices(ctx, pos, ev.sampleOffset); pos = ev.sampleOffset; }
            handleMidi(ev);
        }
        renderVoices(ctx, pos, ctx.numFrames);

        // Stereo chorus + master volume over the whole block.
        float* L = ctx.outputs[0];
        float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;

        const float chMix   = chorusMix_;
        const float chDry   = 1.0f - 0.5f * chMix;             // keep some centre even when wet
        const float chWet   = chMix;
        const float baseDly = chorusBaseSamples_;
        const float depthS  = chorusDepthSamples_;
        const float rInc    = chorusInc_;
        const float rOffset = chorusROffset_;

        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float g   = volume_.process();
            const float dry = L[i];

            chorusL_.write(dry);
            chorusR_.write(dry);

            const float lfoL = 0.5f + 0.5f * fastSin01(chorusPhase_);
            const float lfoR = 0.5f + 0.5f * fastSin01(chorusPhase_ + rOffset);
            chorusPhase_ += rInc;
            if (chorusPhase_ >= 1.0f) chorusPhase_ -= 1.0f;

            const float wetL = chorusL_.readLinear(baseDly + depthS * lfoL);
            const float wetR = chorusR_.readLinear(baseDly + depthS * lfoR);

            const float outLv = (dry * chDry + wetL * chWet) * g;
            const float outRv = (dry * chDry + wetR * chWet) * g;
            L[i] = outLv;
            if (R) R[i] = outRv;
        }
    }

    void parameterChanged(int index, float plainValue) override { (void)index; (void)plainValue; }

private:
    static constexpr int kNumVoices   = 6;
    static constexpr int kChunk       = 64;   // samples per inner render chunk (fixed scratch size)
    static constexpr int kCtrlInterval = 16;  // samples between oscillator-coefficient updates

    struct Voice
    {
        PolyBlepOsc saw1, saw2, saw3;   // detuned saw stack
        PolyBlepOsc pulse;              // PWM pulse
        PolyBlepOsc sub;                // square, one octave down
        SVF filter;
        ADSR ampEnv, filtEnv;
        Smoother glide;
        Smoother pitchBend;             // the Hoover bend: offset (st) gliding to 0
        int note = -1;
        float velGain = 1.0f;
        int ctrl = 0;
    };

    // Per-block parameter snapshot (parameters are atomics the UI thread writes).
    struct Settings
    {
        float sawLvl, detCents, subLvl, pulseLvl, pw, pwmDepth, noiseLvl;
        float pitchEnvSt, cutoff, reso, envAmt, drive, vibDepth, wheelVib;
    } s_{};

    void updateBlockSettings(mpc::ProcessContext& ctx)
    {
        s_.sawLvl   = get(kSawLevel) * 0.01f;
        s_.detCents = get(kDetune)   * 0.01f * 45.0f;   // up to +-45 cents of spread
        s_.subLvl   = get(kSubLevel) * 0.01f;
        s_.pulseLvl = get(kPulseLvl) * 0.01f;
        s_.pw       = get(kPulseWidth) * 0.01f;
        s_.pwmDepth = get(kPwmDepth) * 0.01f * 0.42f;   // modulation depth in pulse-width units
        s_.noiseLvl = get(kNoise)    * 0.01f * 0.35f;
        s_.pitchEnvSt = get(kPitchEnv);
        s_.cutoff   = get(kCutoff);
        s_.reso     = get(kReso) * 0.01f;
        s_.envAmt   = get(kEnvAmount) * 0.01f;
        s_.drive    = get(kDrive) * 0.01f;
        s_.vibDepth = get(kVibDepth);
        s_.wheelVib = get(kWheelVib);

        alloc_.setBendRange((float)getInt(kBendRange));
        volume_.setTarget(dbToGain(get(kVolume)));

        lfo_.setShape(LFO::Shape::Sine);
        lfo_.setFrequency(get(kLfoRate));

        // Chorus coefficients (computed once per block).
        chorusMix_          = get(kChorus) * 0.01f;
        const float depth01 = get(kChorusDepth) * 0.01f;
        const float spread  = get(kSpread) * 0.01f;
        chorusBaseSamples_  = msToSamples(9.0f, ctx.sampleRate);
        chorusDepthSamples_ = msToSamples(1.0f + 5.0f * depth01, ctx.sampleRate);
        chorusInc_          = clamp(get(kChorusRate) / (float)ctx.sampleRate, 0.0f, 0.5f);
        chorusROffset_      = 0.25f + 0.25f * spread;   // L/R phase offset widens with Spread

        const float fa = get(kFAttack), fd = get(kFDecay), fs = get(kFSustain) * 0.01f, fr = get(kFRelease);
        const float aa = get(kAttack),  ad = get(kDecay),  as = get(kSustain) * 0.01f,  ar = get(kRelease);
        const float pt = get(kPitchTime);
        for (auto& v : voices_)
        {
            v.ampEnv.set(aa, ad, as, ar);
            v.filtEnv.set(fa, fd, fs, fr);
            v.pitchBend.setTime(pt, ctx.sampleRate);    // how long the bend takes to land
            v.glide.setTime(get(kGlide), ctx.sampleRate);
            v.filter.setDrive(1.0f + s_.drive * 9.0f);
        }
    }

    void handleMidi(const mpc::MidiEvent& ev)
    {
        if (ev.isNoteOn())
        {
            const int lastNote = alloc_.lastNote();
            const int vi = alloc_.noteOn(ev.note(), ev.velocity());
            Voice& v = voices_[vi];
            const bool wasSounding = v.ampEnv.isActive();
            v.note = ev.note();
            v.velGain = lerp(0.35f, 1.0f, ev.velocity() / 127.0f);
            const float glideMs = get(kGlide);
            if (glideMs > 0.0f && lastNote >= 0)
            {
                if (!wasSounding) v.glide.snap((float)lastNote);
                v.glide.setTarget((float)ev.note());
            }
            else v.glide.snap((float)ev.note());
            if (!wasSounding)
            {
                v.saw1.resetPhase(0.0f); v.saw2.resetPhase(0.33f); v.saw3.resetPhase(0.66f);
                v.pulse.resetPhase(0.12f); v.sub.resetPhase(0.0f);
                v.filter.reset();
            }
            // Every new note starts bent by Pitch Bend semitones and glides home.
            v.pitchBend.snap(s_.pitchEnvSt);
            v.pitchBend.setTarget(0.0f);
            v.ampEnv.noteOn(); v.filtEnv.noteOn();
            v.ctrl = 0;
        }
        else if (ev.isNoteOff())
        {
            const int vi = alloc_.noteOff(ev.note());
            if (vi >= 0) releaseVoice(vi);
        }
        else if (ev.isAllNotesOff())
        {
            alloc_.allNotesOff([this](int vi) { releaseVoice(vi); });
        }
        else if (ev.isController() && ev.controller() == cc::Sustain)
        {
            controllers_.handle(ev);
            alloc_.setSustain(ev.controllerValue() >= 64, [this](int vi) { releaseVoice(vi); });
        }
        else if (ev.isPitchBend())
        {
            alloc_.setPitchBend(ev.pitchBend());
        }
        else controllers_.handle(ev);
    }

    void releaseVoice(int vi)
    {
        voices_[vi].ampEnv.noteOff();
        voices_[vi].filtEnv.noteOff();
    }

    // Render [from, to) of the block for all voices into the mono buffer outputs[0].
    void renderVoices(mpc::ProcessContext& ctx, int from, int to)
    {
        float* out = ctx.outputs[0];
        while (from < to)
        {
            const int n = (to - from) < kChunk ? (to - from) : kChunk;
            for (int i = 0; i < n; ++i) { controllers_.tick(); lfoBuf_[i] = lfo_.process(); }
            const float vibBase = s_.vibDepth + s_.wheelVib * controllers_.modWheel();

            for (int vi = 0; vi < kNumVoices; ++vi)
            {
                Voice& v = voices_[vi];
                if (!v.ampEnv.isActive()) continue;
                renderVoice(v, out + from, n, vibBase);
                if (!v.ampEnv.isActive()) alloc_.voiceFinished(vi);
            }
            from += n;
        }
    }

    void renderVoice(Voice& v, float* out, int n, float vibSemitones)
    {
        const float detLo = centsToRatio(-s_.detCents);
        const float detHi = centsToRatio(s_.detCents);
        for (int i = 0; i < n; ++i)
        {
            const float pbend = v.pitchBend.process();  // semitones, sweeping to 0
            const float fenv = v.filtEnv.process();
            const float aenv = v.ampEnv.process();

            if ((v.ctrl++ % kCtrlInterval) == 0)
            {
                const float note = v.glide.value();
                const float lfo  = lfoBuf_[i];
                const float semis = pbend + lfo * vibSemitones;
                const float hz = alloc_.noteToHz(note) * semitonesToRatio(semis);
                v.saw1.setFrequency(hz * detLo);
                v.saw2.setFrequency(hz);
                v.saw3.setFrequency(hz * detHi);
                v.pulse.setFrequency(hz);
                v.sub.setFrequency(hz * 0.5f);
                // PWM: sweep the pulse width with the LFO.
                v.pulse.setPulseWidth(clamp(s_.pw + s_.pwmDepth * lfo, 0.05f, 0.95f));

                // Filter cutoff = base * 2^(env + keytrack).
                const float octaves = s_.envAmt * fenv * 7.0f
                                    + (note - 60.0f) / 24.0f;   // gentle key tracking
                v.filter.set(s_.cutoff * std::pow(2.0f, clamp(octaves, -10.0f, 10.0f)), s_.reso);
            }
            v.glide.process();

            const float saws = (v.saw1.process() + v.saw2.process() + v.saw3.process()) * (1.0f / 3.0f);
            const float osc  = saws * s_.sawLvl
                             + v.pulse.process() * s_.pulseLvl
                             + v.sub.process()   * s_.subLvl
                             + noise_.nextBipolar() * s_.noiseLvl;
            const float filtered = v.filter.process(osc, SVF::Mode::Lowpass);
            out[i] += filtered * aenv * v.velGain * 0.3f;
        }
    }

    Voice voices_[kNumVoices];
    VoiceAllocator<kNumVoices> alloc_;
    LFO lfo_;
    MidiControllers controllers_;
    Smoother volume_;
    Xorshift32 noise_{0x1234567u};

    // Chorus
    DelayLine chorusL_, chorusR_;
    float chorusPhase_ = 0.0f, chorusInc_ = 0.0f;
    float chorusMix_ = 0.0f, chorusBaseSamples_ = 400.0f, chorusDepthSamples_ = 128.0f, chorusROffset_ = 0.5f;

    float lfoBuf_[kChunk] = {0};
};

MPC_PLUGIN_ENTRY(Hoover)
