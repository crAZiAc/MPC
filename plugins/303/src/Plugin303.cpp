// Plugin303.cpp - "303": an acid bass line synthesizer with its own 16-step sequencer, for the MPC.
//
// SPDX-License-Identifier: MIT
//
// An emulation of the Roland TB-303 Bass Line, written from scratch (no samples, no code from anyone
// else). Both halves of the original are here:
//
//   THE VOICE (monophonic)
//     VCO      one oscillator, Saw or Square, + Tuning.
//     VCF      4-pole resonant low-pass (zero-delay-feedback ladder) with tanh saturation in the
//              feedback path: the squelch. Like the 303 it does NOT track the keyboard.
//     MEG      filter envelope: instant attack, exponential decay set by Decay. Env Mod sets how far
//              it opens the filter (and, as on the 303, lowers the base cutoff a little as it rises).
//     VEG      amp envelope: gate-driven, fast attack, very slow decay, quick release.
//     ACCENT   an accented note is louder, its filter sweep is stronger and its decay is forced short.
//              The accent also charges an "accent capacitor": accents in a row build on each other,
//              which gives the 303's rising "wow" on runs of accents.
//     SLIDE    glides to the next note without retriggering the envelopes (the gate stays open).
//     DRIVE    optional output saturation (the classic distorted acid sound).
//
//   THE SEQUENCER (16 steps)
//     per step: Note (C0..C4), Mode (Note / Tie / Rest), Accent, Slide.
//     Steps 1..16, Rate 1/8, 1/16, 1/16T, 1/32, Swing 50..75 % (MPC style; 50 = straight).
//     Gate is half a step, except into a Tie or out of a Slide step, where it stays open.
//
//   WRITE (easier pattern entry)
//     Step Rec  turn it on and play pads/keys: each note is written into the next step (Rec Step shows
//               which) and the pointer moves on, wrapping after the last step. Hit hard (velocity >=
//               Acc Vel) = Accent; hold the previous key while playing the next = Slide on the previous
//               step. The Rest and Tie buttons write a rest / tie. You hear each note as you enter it.
//     Generate  writes a new random pattern in the chosen Scale (from C1; the key you play transposes it)
//               with Density (notes vs rests), Acc Prob, Slide Prob and a 1- or 2-octave Range.
//     Shift < / Shift >  rotate the pattern (the first Steps steps) one step left / right.
//   These are ordinary parameters the plugin writes itself, so the result is saved with the project.
//
//   PLAY MODES
//     Pattern  the sequencer plays. While the MPC transport runs it locks to the song position (step 1
//              on the bar); with the transport stopped, holding a pad runs the pattern from step 1.
//              The last key pressed transposes the pattern (C3 / MIDI 60 = as programmed).
//     MIDI     play it like a mono synth from pads or the MPC sequencer: last-note priority, notes that
//              overlap SLIDE, velocity >= Acc Vel is an ACCENT.
//
// Signal flow: VCO -> ladder VCF (cutoff = base * 2^(MEG + accent)) -> VCA (VEG * accent) -> Drive
//              -> DC blocker -> Volume -> both outputs.
//
// Realtime: no allocation, locks or I/O in process(); everything per block reads atomics once.
// Parameter 0 (Volume) is harmless. Parameter ids and order are permanent: append only.

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/oscillator.h"
#include "dsp/adsr.h"
#include "dsp/smoother.h"
#include "dsp/noise.h"

#include <string>
#include <vector>

using namespace mpc::dsp;

namespace {

constexpr int kNumSteps    = 16;
constexpr int kNoteLowest  = 24;    // choice index 0 = MIDI 24 = "C0" (MIDI 60 = C3, the MPC's naming)
constexpr int kNoteCount   = 49;    // C0 .. C4
constexpr int kStepParams  = 4;     // note, mode, accent, slide

enum StepMode { kModeNote = 0, kModeTie = 1, kModeRest = 2 };

std::string noteName(int midi)
{
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string(names[midi % 12]) + std::to_string(midi / 12 - 2);   // 60 -> C3
}

// A pattern written as text, one entry per step: "C1", "D#1 A" (accent), "C2 S" (slide), "G1 AS",
// "-" (rest), "~" (tie). Only used in the constructor (allocates).
struct StepDef { int noteIndex; int mode; bool accent; bool slide; };

std::vector<StepDef> parsePattern(const std::vector<const char*>& text)
{
    std::vector<StepDef> out;
    for (int i = 0; i < kNumSteps; ++i)
    {
        StepDef s{12, kModeNote, false, false};          // default C1
        const std::string t = i < (int)text.size() ? text[(size_t)i] : "-";
        if (t == "-") s.mode = kModeRest;
        else if (t == "~") s.mode = kModeTie;
        else
        {
            static const char* letters = "C D EF G A B";  // index = semitone
            int semi = 0; size_t p = 0;
            for (int k = 0; k < 12; ++k) if (letters[k] == t[0]) { semi = k; break; }
            p = 1;
            if (p < t.size() && t[p] == '#') { ++semi; ++p; }
            int octave = 1;
            if (p < t.size() && t[p] >= '0' && t[p] <= '9') { octave = t[p] - '0'; ++p; }
            const int midi = 12 * (octave + 2) + semi;    // C1 = 36
            s.noteIndex = mpc::clamp(midi - kNoteLowest, 0, kNoteCount - 1);
            const std::string flags = p < t.size() ? t.substr(p) : "";
            s.accent = flags.find('A') != std::string::npos;
            s.slide  = flags.find('S') != std::string::npos;
        }
        out.push_back(s);
    }
    return out;
}

// --- zero-delay-feedback 4-pole ladder low-pass ----------------------------------------------
class Ladder
{
public:
    void setSampleRate(double sr) { sr_ = (float)sr; }
    void reset() { s_[0] = s_[1] = s_[2] = s_[3] = 0.0f; }
    // cutoff in Hz, k = feedback 0..~3.9 (4 = self-oscillation).
    void set(float cutoffHz, float k)
    {
        cutoffHz = clamp(cutoffHz, 20.0f, 0.45f * sr_);
        const float g = std::tan(kPi * cutoffHz / sr_);
        G_ = g / (1.0f + g);
        k_ = k;
    }
    float process(float x)
    {
        const float G = G_, b = 1.0f - G;
        // Output estimate from the current states (linear solve of the feedback loop).
        const float S = G * G * G * b * s_[0] + G * G * b * s_[1] + G * b * s_[2] + b * s_[3];
        const float G4 = G * G * G * G;
        const float y4 = (G4 * x + S) / (1.0f + k_ * G4);
        // Saturating feedback: the 303's "squelch" and why it never gets harsh at high resonance.
        float u = fastTanh(x - k_ * y4);
        for (int i = 0; i < 4; ++i)
        {
            const float v = (u - s_[i]) * G;
            const float y = v + s_[i];
            s_[i] = y + v;
            u = y;
        }
        return u;
    }

private:
    float sr_ = 44100.0f, G_ = 0.1f, k_ = 0.0f;
    float s_[4] = {0, 0, 0, 0};
};

} // namespace

class Plugin303 : public mpc::Plugin
{
public:
    // Parameter indices. PERMANENT: only ever append.
    enum Params
    {
        kVolume = 0,
        kTuning, kWave, kCutoff, kReso, kEnvMod, kDecay, kAccent,
        kDrive, kSlideTime, kAccVel,
        kPlayMode, kSteps, kRate, kSwing,
        kStepBase,                                        // then 16 x {Note, Mode, Accent, Slide}
        // --- WRITE page (appended in v1.1) ---
        kRec = kStepBase + kNumSteps * kStepParams, kRecPos, kRest, kTie,
        kGenerate, kScale, kDensity, kRange, kAccProb, kSlideProb, kShiftL, kShiftR,
        kNumParams
    };
    static int stepParam(int step, int field) { return kStepBase + step * kStepParams + field; }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name         = "303";
        i.vendor       = "crAZiAc";                      // must match plugin.json "manufacturer"
        i.uniqueId     = MPC_FOURCC('C', 'I', 'e', 'l');  // must match plugin.json "uid"
        i.version      = 1100;
        i.isInstrument = true;
        i.numInputs    = 0;
        i.numOutputs   = 2;
        return i;
    }

    Plugin303() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        const std::vector<StepDef> squelch = parsePattern(kPatternSquelch);

        // --- voice -----------------------------------------------------------------------------
        addParam(floatParam("volume",  "Volume",     -40.0f, 6.0f,  -8.0f, "dB", 1));
        addParam(floatParam("tuning",  "Tuning",     -12.0f, 12.0f,  0.0f, "st", 2));
        addParam(choiceParam("wave",   "Waveform",   {"Saw", "Square"}, 0));
        addParam(logParam  ("cutoff",  "Cutoff",      60.0f, 6000.0f, 500.0f, "Hz", 0));
        addParam(floatParam("reso",    "Resonance",    0.0f, 100.0f,  75.0f, "%", 0));
        addParam(floatParam("envmod",  "Env Mod",      0.0f, 100.0f,  60.0f, "%", 0));
        addParam(logParam  ("decay",   "Decay",      200.0f, 2500.0f, 500.0f, "ms", 0));
        addParam(floatParam("accent",  "Accent",       0.0f, 100.0f,  70.0f, "%", 0));
        addParam(floatParam("drive",   "Drive",        0.0f, 100.0f,  15.0f, "%", 0));
        addParam(logParam  ("slide",   "Slide Time",  10.0f, 300.0f,  60.0f, "ms", 0));
        addParam(intParam  ("accvel",  "Acc Vel",      1, 127, 100));
        // --- sequencer -------------------------------------------------------------------------
        addParam(choiceParam("mode",   "Play Mode",  {"MIDI", "Pattern"}, 1));
        addParam(intParam  ("steps",   "Steps",        1, kNumSteps, kNumSteps));
        addParam(choiceParam("rate",   "Rate",       {"1/8", "1/16", "1/16T", "1/32"}, 1));
        addParam(floatParam("swing",   "Swing",       50.0f, 75.0f,  50.0f, "%", 0));
        // --- 16 steps --------------------------------------------------------------------------
        std::vector<std::string> notes;
        for (int i = 0; i < kNoteCount; ++i) notes.push_back(noteName(kNoteLowest + i));
        for (int s = 0; s < kNumSteps; ++s)
        {
            const std::string n = std::to_string(s + 1);
            const StepDef& d = squelch[(size_t)s];
            addParam(choiceParam(("n" + n).c_str(), ("Note " + n).c_str(), notes, d.noteIndex));
            addParam(choiceParam(("m" + n).c_str(), ("Mode " + n).c_str(), {"Note", "Tie", "Rest"}, d.mode));
            addParam(boolParam (("a" + n).c_str(), ("Accent " + n).c_str(), d.accent));
            addParam(boolParam (("s" + n).c_str(), ("Slide " + n).c_str(), d.slide));
        }
        // --- write page: step record, generator, shift (momentary buttons reset themselves) -----
        addParam(boolParam ("rec",      "Step Rec",   false));
        addParam(intParam  ("recpos",   "Rec Step",   1, kNumSteps, 1));
        addParam(boolParam ("wrest",    "Rest",       false));
        addParam(boolParam ("wtie",     "Tie",        false));
        addParam(boolParam ("gen",      "Generate",   false));
        addParam(choiceParam("scale",   "Scale",      {"Minor", "Phrygian", "Dorian", "Blues", "Min Penta", "Chromatic"}, 0));
        addParam(floatParam("density",  "Density",    10.0f, 100.0f, 75.0f, "%", 0));
        addParam(choiceParam("range",   "Range",      {"1 Oct", "2 Oct"}, 1));
        addParam(floatParam("accprob",  "Acc Prob",    0.0f, 100.0f, 30.0f, "%", 0));
        addParam(floatParam("slideprob","Slide Prob",  0.0f, 100.0f, 25.0f, "%", 0));
        addParam(boolParam ("shiftl",   "Shift <",    false));
        addParam(boolParam ("shiftr",   "Shift >",    false));
        if (numParams() != kNumParams)
            mpc::log("303: parameter count mismatch (%d vs %d)", numParams(), (int)kNumParams);

        // --- built-in programs: a sound and a pattern each ---------------------------------------
        program("Squelch",      {}, kPatternSquelch);
        program("Rubber Bass",  {{kWave, 1}, {kCutoff, 350}, {kReso, 35}, {kEnvMod, 35}, {kDecay, 300},
                                 {kAccent, 45}, {kDrive, 0}}, kPatternRubber);
        program("Acid Scream",  {{kCutoff, 700}, {kReso, 92}, {kEnvMod, 80}, {kDecay, 900}, {kAccent, 90},
                                 {kDrive, 55}}, kPatternScream);
        program("Slide Away",   {{kCutoff, 450}, {kReso, 70}, {kEnvMod, 55}, {kDecay, 1200}, {kAccent, 60},
                                 {kSlideTime, 80}, {kDrive, 10}}, kPatternSlide);
        program("Hypno 8ths",   {{kWave, 1}, {kCutoff, 600}, {kReso, 80}, {kEnvMod, 45}, {kDecay, 700},
                                 {kSteps, 8}, {kRate, 0}, {kDrive, 20}}, kPatternHypno);
        program("Init Pattern", {{kCutoff, 800}, {kReso, 50}, {kEnvMod, 50}, {kDecay, 600}, {kAccent, 50},
                                 {kDrive, 0}}, kPatternInit);

        // Style presets (v1.1): original patterns in the spirit of famous acid players, not transcriptions.
        // Josh Wink style: one note hammered in 16ths, resonance near self-oscillation, a long decay to sweep.
        program("Wink Rise",    {{kCutoff, 220}, {kReso, 95}, {kEnvMod, 80}, {kDecay, 1800}, {kAccent, 75},
                                 {kDrive, 35}, {kSlideTime, 60}}, kPatternWinkRise);
        program("Wink Bounce",  {{kWave, 1}, {kCutoff, 500}, {kReso, 76}, {kEnvMod, 55}, {kDecay, 600}, {kAccent, 70},
                                 {kDrive, 15}, {kSwing, 56}}, kPatternWinkBounce);
        // Joey Beltram style: hard, distorted, minimal and relentless.
        program("Beltram Drive", {{kCutoff, 380}, {kReso, 88}, {kEnvMod, 75}, {kDecay, 300}, {kAccent, 95},
                                 {kDrive, 85}, {kVolume, -10}}, kPatternBeltramDrive);
        program("Beltram Rush", {{kCutoff, 500}, {kReso, 90}, {kEnvMod, 70}, {kDecay, 450}, {kAccent, 85},
                                 {kDrive, 65}, {kVolume, -9}}, kPatternBeltramRush);
        // Classic late-80s Chicago acid: loose swing, long slides, ties.
        program("Chicago Jack", {{kCutoff, 600}, {kReso, 82}, {kEnvMod, 60}, {kDecay, 1000}, {kAccent, 65},
                                 {kDrive, 5}, {kSlideTime, 70}, {kSwing, 58}, {kVolume, -5}}, kPatternChicago);
        // A 12-step triplet loop that rolls against the beat.
        program("Triplet Acid", {{kCutoff, 450}, {kReso, 85}, {kEnvMod, 65}, {kDecay, 800}, {kAccent, 70},
                                 {kDrive, 25}, {kRate, 2}, {kSteps, 12}}, kPatternTriplet);
    }

    // ----- lifecycle --------------------------------------------------------------------------
    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        sr_ = (float)sampleRate;
        osc_.setSampleRate(sampleRate);
        filter_.setSampleRate(sampleRate);
        veg_.setSampleRate(sampleRate);
        pitch_.setTime(20.0f, sampleRate);
        volume_.setTime(10.0f, sampleRate);
        accCharge_ = onePoleCoeff(20.0f, sampleRate);     // accent capacitor: fast charge ...
        accDischarge_ = onePoleCoeff(160.0f, sampleRate); // ... slow discharge, so accents stack
        reset();
    }

    void reset() override
    {
        filter_.reset();
        veg_.reset();
        osc_.resetPhase();
        meg_ = 0.0f; accCap_ = 0.0f; accentNote_ = false; gateOpen_ = false;
        dcX_ = dcY_ = 0.0f;
        pitch_.snap(36.0f);
        numHeld_ = 0; transpose_ = 0; bend_ = 0.0f;
        freeRunning_ = false; freePpq_ = 0.0; currentStep_ = -1; lastIndex_ = -1;
        prevSlide_ = false; holdGate_ = false; wasPlaying_ = false; lastMode_ = -1;
        ctrl_ = 0;
        volume_.snap(dbToGain(get(kVolume)));
    }

    // ----- audio ------------------------------------------------------------------------------
    void process(mpc::ProcessContext& ctx) override
    {
        readBlockSettings();
        float* L = ctx.outputs[0];
        float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;

        handleWriteButtons();
        // Step Rec takes over: the pattern does not run while you record; notes are auditioned as in MIDI mode.
        const bool patternMode = (playMode_ == 1) && !rec_;
        const int modeKey = playMode_ + (rec_ ? 2 : 0);
        if (modeKey != lastMode_) { gateOff(); currentStep_ = -1; lastIndex_ = -1; numHeld_ = 0; freeRunning_ = false; lastMode_ = modeKey; }

        // Clock for this block.
        const double bpm = (ctx.transport.tempoValid && ctx.transport.bpm > 1.0) ? ctx.transport.bpm : 120.0;
        const double ppqPerSample = bpm / 60.0 / (double)sr_;
        const bool playing = ctx.transport.playing;
        const bool synced = patternMode && playing;
        if (patternMode && wasPlaying_ && !playing) { gateOff(); currentStep_ = -1; lastIndex_ = -1; }
        if (synced && !wasPlaying_) { currentStep_ = -1; lastIndex_ = -1; freeRunning_ = false; }
        wasPlaying_ = playing;
        double ppq = (synced && ctx.transport.ppqValid) ? ctx.transport.ppqPos : freePpq_;

        int ev = 0;
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            while (ev < ctx.numMidiEvents && ctx.midi[ev].sampleOffset <= i) handleMidi(ctx.midi[ev++], patternMode, playing);

            if (patternMode && (synced || freeRunning_))
            {
                if (!synced) ppq = freePpq_;
                runSequencer(ppq);
                ppq += ppqPerSample;
                if (!synced) freePpq_ = ppq;
            }

            L[i] = renderSample();
        }
        while (ev < ctx.numMidiEvents) handleMidi(ctx.midi[ev++], patternMode, playing);

        for (int i = 0; i < ctx.numFrames; ++i)
        {
            L[i] *= volume_.process();
            if (R) R[i] = L[i];
        }
    }

private:
    // ----- patterns used by the programs (text, see parsePattern) -------------------------------
    static const std::vector<const char*> kPatternSquelch, kPatternRubber, kPatternScream,
                                          kPatternSlide, kPatternHypno, kPatternInit,
                                          kPatternWinkRise, kPatternWinkBounce, kPatternBeltramDrive,
                                          kPatternBeltramRush, kPatternChicago, kPatternTriplet;

    void program(const char* name, std::initializer_list<std::pair<int, float>> sound,
                 const std::vector<const char*>& pattern)
    {
        std::vector<float> v((size_t)numParams());
        for (int i = 0; i < numParams(); ++i) v[(size_t)i] = param(i).def;
        for (const auto& o : sound) v[(size_t)o.first] = o.second;
        const std::vector<StepDef> steps = parsePattern(pattern);
        for (int s = 0; s < kNumSteps; ++s)
        {
            v[(size_t)stepParam(s, 0)] = (float)steps[(size_t)s].noteIndex;
            v[(size_t)stepParam(s, 1)] = (float)steps[(size_t)s].mode;
            v[(size_t)stepParam(s, 2)] = steps[(size_t)s].accent ? 1.0f : 0.0f;
            v[(size_t)stepParam(s, 3)] = steps[(size_t)s].slide ? 1.0f : 0.0f;
        }
        addProgram(name, std::move(v));
    }

    struct Step { int note; int mode; bool accent; bool slide; };

    void readBlockSettings()
    {
        tuning_    = get(kTuning);
        square_    = getInt(kWave) == 1;
        cutoff_    = get(kCutoff);
        k_         = get(kReso) * 0.01f * 3.85f;
        envMod_    = get(kEnvMod) * 0.01f;
        decayMs_   = get(kDecay);
        accentAmt_ = get(kAccent) * 0.01f;
        drive_     = get(kDrive) * 0.01f;
        slideMs_   = get(kSlideTime);
        accVel_    = getInt(kAccVel);
        playMode_  = getInt(kPlayMode);
        numSteps_  = clamp(getInt(kSteps), 1, kNumSteps);
        static const double kStepPpq[4] = {0.5, 0.25, 1.0 / 6.0, 0.125};
        stepPpq_   = kStepPpq[clamp(getInt(kRate), 0, 3)];
        swing_     = clamp(get(kSwing), 50.0f, 75.0f) * 0.01f;
        for (int s = 0; s < kNumSteps; ++s)
        {
            steps_[s].note   = kNoteLowest + getInt(stepParam(s, 0));
            steps_[s].mode   = getInt(stepParam(s, 1));
            steps_[s].accent = getBool(stepParam(s, 2));
            steps_[s].slide  = getBool(stepParam(s, 3));
        }
        osc_.setWave(square_ ? Wave::Square : Wave::Saw);
        veg_.set(2.0f, 3500.0f, 0.0f, 8.0f);
        megCoefNormal_ = std::exp(-2.3f / (decayMs_ * 0.001f * sr_));    // ~10 % after Decay ms
        megCoefAccent_ = std::exp(-2.3f / (200.0f * 0.001f * sr_));      // accents decay fast
        pitch_.setTime(slideMs_ / 3.0f, sr_);                            // ~95 % of the way in Slide Time
        volume_.setTarget(dbToGain(get(kVolume)));
    }

    // ----- notes and gate ---------------------------------------------------------------------
    void trigger(int note, bool accent)
    {
        pitch_.snap((float)note);
        accentNote_ = accent;
        meg_ = 1.0f;
        veg_.noteOn();
        gateOpen_ = true;
        ctrl_ = 0;
    }
    void slideTo(int note, bool accent)
    {
        pitch_.setTarget((float)note);
        accentNote_ = accent;
        gateOpen_ = true;
    }
    void gateOff()
    {
        if (gateOpen_) veg_.noteOff();
        gateOpen_ = false;
        holdGate_ = false;
    }

    // ----- the sequencer ----------------------------------------------------------------------
    // Called every sample while the pattern runs. ppq = song position in quarter notes.
    void runSequencer(double ppq)
    {
        const double pairLen = 2.0 * stepPpq_;
        const double pair = std::floor(ppq / pairLen);
        const double pos = ppq - pair * pairLen;
        const double secondStart = pairLen * (double)swing_;
        long long logical;
        double posInStep, stepLen;
        if (pos < secondStart) { logical = (long long)pair * 2;     posInStep = pos;               stepLen = secondStart; }
        else                   { logical = (long long)pair * 2 + 1; posInStep = pos - secondStart; stepLen = pairLen - secondStart; }

        if (logical != currentStep_)
        {
            currentStep_ = logical;
            long long idx = logical % numSteps_;
            if (idx < 0) idx += numSteps_;
            startStep((int)idx);
        }
        if (gateOpen_ && !holdGate_ && posInStep >= 0.5 * stepLen) gateOff();
    }

    void startStep(int idx)
    {
        const Step& st = steps_[idx];
        const Step& next = steps_[(idx + 1) % numSteps_];
        const bool first = (lastIndex_ < 0);
        lastIndex_ = idx;
        if (st.mode == kModeRest)
        {
            gateOff();
            prevSlide_ = false;
            return;
        }
        if (st.mode == kModeTie)
        {
            if (!gateOpen_ || first) { gateOff(); prevSlide_ = false; return; }
            // Gate stays open: the previous note simply continues.
        }
        else
        {
            const int note = clamp(st.note + transpose_, 0, 127);
            if (prevSlide_ && gateOpen_ && !first) slideTo(note, st.accent);
            else trigger(note, st.accent);
        }
        prevSlide_ = st.slide;
        holdGate_ = st.slide || next.mode == kModeTie;   // keep the gate open into a tie / out of a slide
    }

    // ----- MIDI -------------------------------------------------------------------------------
    void handleMidi(const mpc::MidiEvent& e, bool patternMode, bool playing)
    {
        if (e.isNoteOn())
        {
            const int n = e.note();
            if (patternMode)
            {
                transpose_ = n - 60;                       // C3 plays the pattern as programmed
                const bool wasEmpty = (numHeld_ == 0);
                pushHeld(n);
                if (wasEmpty && !playing) { freeRunning_ = true; freePpq_ = 0.0; currentStep_ = -1; lastIndex_ = -1; prevSlide_ = false; }
                return;
            }
            const bool accent = e.velocity() >= accVel_;
            const bool legato = (numHeld_ > 0) && gateOpen_;
            if (rec_) recordNote(n, accent, numHeld_ > 0);
            pushHeld(n);
            if (legato) slideTo(n, accent);               // overlapping notes slide, like a 303 tie+slide
            else trigger(n, accent);
        }
        else if (e.isNoteOff())
        {
            const int n = e.note();
            const bool wasTop = numHeld_ > 0 && held_[numHeld_ - 1] == n;
            removeHeld(n);
            if (patternMode)
            {
                if (numHeld_ == 0 && freeRunning_) { freeRunning_ = false; gateOff(); }
                return;
            }
            if (numHeld_ == 0) gateOff();
            else if (wasTop) slideTo(held_[numHeld_ - 1], accentNote_);   // back to the note still held
        }
        else if (e.isAllNotesOff())
        {
            numHeld_ = 0;
            freeRunning_ = false;
            gateOff();
        }
        else if (e.isPitchBend())
        {
            bend_ = 2.0f * (float)e.pitchBend() / 8192.0f;   // +-2 semitones
        }
    }
    // ----- WRITE page ------------------------------------------------------------------------
    // Momentary buttons (Rest, Tie, Generate, Shift) are switched on by the host and reset here.
    void handleWriteButtons()
    {
        const bool rec = getBool(kRec);
        if (rec && !rec_) { setAndNotify(kRecPos, 1.0f); lastRecPos_ = -1; }   // recording starts at step 1
        rec_ = rec;
        if (getBool(kRest))     { if (rec_) writeStep(kModeRest); setAndNotify(kRest, 0.0f); }
        if (getBool(kTie))      { if (rec_) writeStep(kModeTie);  setAndNotify(kTie, 0.0f); }
        if (getBool(kGenerate)) { generate();                     setAndNotify(kGenerate, 0.0f); }
        if (getBool(kShiftL))   { rotate(+1);                     setAndNotify(kShiftL, 0.0f); }
        if (getBool(kShiftR))   { rotate(-1);                     setAndNotify(kShiftR, 0.0f); }
        drainNotifications(16);
    }

    // Step Rec: write a played note into the current step and move on.
    void recordNote(int n, bool accent, bool legato)
    {
        while (n < kNoteLowest) n += 12;                            // fold into C0..C4
        while (n > kNoteLowest + kNoteCount - 1) n -= 12;
        const int pos = recPos();
        if (legato && lastRecPos_ >= 0) setAndNotify(stepParam(lastRecPos_, 3), 1.0f);   // slide into this note
        setAndNotify(stepParam(pos, 0), (float)(n - kNoteLowest));
        setAndNotify(stepParam(pos, 1), (float)kModeNote);
        setAndNotify(stepParam(pos, 2), accent ? 1.0f : 0.0f);
        setAndNotify(stepParam(pos, 3), 0.0f);
        advanceRec(pos);
    }
    void writeStep(int mode)
    {
        const int pos = recPos();
        setAndNotify(stepParam(pos, 1), (float)mode);
        setAndNotify(stepParam(pos, 2), 0.0f);
        setAndNotify(stepParam(pos, 3), 0.0f);
        advanceRec(pos);
    }
    int recPos() const { return clamp(getInt(kRecPos) - 1, 0, numSteps_ - 1); }
    void advanceRec(int pos)
    {
        lastRecPos_ = pos;
        setAndNotify(kRecPos, (float)((pos + 1) % numSteps_ + 1));
    }

    // Generate: a random acid line in the chosen scale.
    void generate()
    {
        static const int kScales[6][12] = {
            {0, 2, 3, 5, 7, 8, 10, -1}, {0, 1, 3, 5, 7, 8, 10, -1}, {0, 2, 3, 5, 7, 9, 10, -1},
            {0, 3, 5, 6, 7, 10, -1},    {0, 3, 5, 7, 10, -1},        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}};
        const int* scale = kScales[clamp(getInt(kScale), 0, 5)];
        int degrees = 0;
        while (degrees < 12 && scale[degrees] >= 0) ++degrees;
        const float density = get(kDensity) * 0.01f, accProb = get(kAccProb) * 0.01f, slideProb = get(kSlideProb) * 0.01f;
        const bool twoOct = getInt(kRange) == 1;
        rng_.reseed(rng_.next() ^ (uint32_t)(genCount_++ * 2654435761u));

        int mode[kNumSteps];
        for (int s = 0; s < kNumSteps; ++s)
        {
            if (s == 0 || rng_.nextFloat() < density) mode[s] = kModeNote;
            else mode[s] = (mode[s - 1] != kModeRest && rng_.nextFloat() < 0.25f) ? kModeTie : kModeRest;
        }
        for (int s = 0; s < kNumSteps; ++s)
        {
            // Root-heavy, with octave jumps: the classic acid shape.
            int semi = rng_.nextFloat() < 0.35f ? 0 : scale[rng_.next() % (uint32_t)degrees];
            if (twoOct && rng_.nextFloat() < 0.3f) semi += 12;
            const bool noteNext = mode[(s + 1) % kNumSteps] == kModeNote;
            setAndNotify(stepParam(s, 0), (float)(12 + semi));       // index 12 = C1
            setAndNotify(stepParam(s, 1), (float)mode[s]);
            setAndNotify(stepParam(s, 2), (mode[s] == kModeNote && rng_.nextFloat() < accProb) ? 1.0f : 0.0f);
            setAndNotify(stepParam(s, 3), (mode[s] != kModeRest && noteNext && rng_.nextFloat() < slideProb) ? 1.0f : 0.0f);
        }
    }

    // Shift: rotate the first Steps steps; dir +1 = left (step 2 becomes step 1).
    void rotate(int dir)
    {
        const int n = numSteps_;
        if (n < 2) return;
        float tmp[kNumSteps][kStepParams];
        for (int s = 0; s < n; ++s)
            for (int f = 0; f < kStepParams; ++f) tmp[s][f] = get(stepParam((s + dir + n) % n, f));
        for (int s = 0; s < n; ++s)
            for (int f = 0; f < kStepParams; ++f) setAndNotify(stepParam(s, f), tmp[s][f]);
    }

    // Writes a parameter and queues a host notification (sent a few per block, so the MPC screen follows).
    void setAndNotify(int i, float plain)
    {
        set(i, plain);
        if (!notifyPending_[i] && numNotify_ < kNumParams) { notifyPending_[i] = true; notifyQueue_[numNotify_++] = i; }
    }
    void drainNotifications(int maxCount)
    {
        int sent = 0;
        while (sent < maxCount && notifyHead_ < numNotify_)
        {
            const int i = notifyQueue_[notifyHead_++];
            notifyPending_[i] = false;
            notifyHostParameterChanged(i);
            ++sent;
        }
        if (notifyHead_ >= numNotify_) notifyHead_ = numNotify_ = 0;
    }

    void pushHeld(int n)
    {
        removeHeld(n);
        if (numHeld_ < kMaxHeld) held_[numHeld_++] = n;
    }
    void removeHeld(int n)
    {
        int j = 0;
        for (int i = 0; i < numHeld_; ++i) if (held_[i] != n) held_[j++] = held_[i];
        numHeld_ = j;
    }

    // ----- one sample of the voice ------------------------------------------------------------
    float renderSample()
    {
        const float note = pitch_.process();
        // MEG: exponential decay; accented notes use the short accent decay.
        meg_ *= accentNote_ ? megCoefAccent_ : megCoefNormal_;
        if (meg_ < 1e-6f) meg_ = 0.0f;                                   // no denormals
        // Accent capacitor: follows the MEG on accented notes, bleeds away slowly, so accents stack.
        const float accTarget = accentNote_ ? meg_ : 0.0f;
        accCap_ += (accTarget - accCap_) * (accTarget > accCap_ ? accCharge_ : accDischarge_);
        if (accCap_ < 1e-6f) accCap_ = 0.0f;
        const float amp = veg_.process();

        if ((ctrl_++ & 7) == 0)
        {
            const float hz = 440.0f * std::pow(2.0f, (note + tuning_ + bend_ - 69.0f) * (1.0f / 12.0f));
            osc_.setFrequency(hz);
            // Base cutoff drops a little as Env Mod rises (as on the 303), then the envelopes open it.
            const float octaves = envMod_ * (4.2f * meg_ - 0.9f) + accentAmt_ * 2.6f * accCap_;
            filter_.set(cutoff_ * std::pow(2.0f, clamp(octaves, -6.0f, 7.0f)), k_);
        }
        if (amp <= 0.0f && !gateOpen_)
        {
            // Silent: let the DC blocker settle, then park everything at exactly zero.
            dcX_ = 0.0f; dcY_ *= 0.995f;
            if (std::fabs(dcY_) < 1e-7f) { dcY_ = 0.0f; filter_.reset(); }
            return dcY_;
        }

        float x = osc_.process() * (square_ ? 0.8f : 1.0f);
        float y = filter_.process(x * 0.9f) * (1.0f + 0.45f * k_);      // partial passband make-up
        const float accentGain = accentNote_ ? 1.0f + accentAmt_ * (0.35f + 0.65f * meg_) : 1.0f;
        y *= amp * accentGain;
        if (drive_ > 0.0f)
        {
            const float d = 1.0f + drive_ * 9.0f;
            y = fastTanh(y * d) / fastTanh(d) * (1.0f + drive_ * 0.4f);
        }
        // DC blocker (the 303's output coupling).
        const float out = y - dcX_ + 0.995f * dcY_;
        dcX_ = y; dcY_ = out;
        return out * 0.6f;
    }

    // ----- state -----------------------------------------------------------------------------
    static constexpr int kMaxHeld = 16;

    float sr_ = 44100.0f;
    PolyBlepOsc osc_;
    Ladder filter_;
    ADSR veg_;
    Smoother pitch_, volume_;
    float meg_ = 0.0f, accCap_ = 0.0f, accCharge_ = 0.0f, accDischarge_ = 0.0f;
    float megCoefNormal_ = 0.999f, megCoefAccent_ = 0.99f;
    float dcX_ = 0.0f, dcY_ = 0.0f;
    bool accentNote_ = false, gateOpen_ = false, holdGate_ = false, prevSlide_ = false;
    unsigned ctrl_ = 0;

    // per-block settings
    float tuning_ = 0.0f, cutoff_ = 500.0f, k_ = 0.0f, envMod_ = 0.5f, decayMs_ = 500.0f, accentAmt_ = 0.5f;
    float drive_ = 0.0f, slideMs_ = 60.0f, swing_ = 0.5f, bend_ = 0.0f;
    bool square_ = false;
    int accVel_ = 100, playMode_ = 1, numSteps_ = kNumSteps;
    double stepPpq_ = 0.25;
    Step steps_[kNumSteps] = {};

    // sequencer / MIDI state
    int held_[kMaxHeld] = {0};
    int numHeld_ = 0, transpose_ = 0, lastIndex_ = -1, lastMode_ = -1;
    long long currentStep_ = -1;
    bool freeRunning_ = false, wasPlaying_ = false;
    double freePpq_ = 0.0;

    // write page state
    bool rec_ = false;
    int lastRecPos_ = -1;
    Xorshift32 rng_{0x303303u};
    uint32_t genCount_ = 1;
    int notifyQueue_[kNumParams] = {0};
    bool notifyPending_[kNumParams] = {false};
    int numNotify_ = 0, notifyHead_ = 0;
};

// Original patterns (C1 = MIDI 36; A = accent, S = slide, - = rest, ~ = tie).
const std::vector<const char*> Plugin303::kPatternSquelch = {
    "C1 A", "C1", "C2 S", "C1", "D#1 A", "C1", "-", "C1 S", "G1", "C1 A", "C2", "~", "A#0", "C1 AS", "D#2", "C1"};
const std::vector<const char*> Plugin303::kPatternRubber = {
    "C1", "-", "C1", "C2", "-", "C1", "A#0 S", "C1", "C1", "-", "G0", "C1 S", "D#1", "-", "C1 A", "F1"};
const std::vector<const char*> Plugin303::kPatternScream = {
    "C1 A", "C2 S", "C1", "C1 A", "D#2 S", "C2", "C1 A", "-", "C1 AS", "G1", "C1", "C2 A", "F1 S", "D#1", "C1 A", "C2"};
const std::vector<const char*> Plugin303::kPatternSlide = {
    "C1 S", "D#1 S", "G1 S", "C2", "-", "C1 S", "A#1 S", "G1", "C1 S", "C2 S", "D#2 S", "C2", "-", "G1 S", "F1 S", "D#1"};
const std::vector<const char*> Plugin303::kPatternHypno = {
    "C1 A", "C2 S", "C1", "G1", "C1 A", "D#1 S", "C1", "C2", "C1 A", "C2 S", "C1", "G1", "C1 A", "D#1 S", "C1", "C2"};
const std::vector<const char*> Plugin303::kPatternInit = {
    "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1", "C1"};
const std::vector<const char*> Plugin303::kPatternWinkRise = {
    "C1 A", "C1", "C1", "C1 S", "C2", "C1", "C1 A", "C1", "C1", "C1 S", "D#1", "C1", "C1 A", "C1", "C2 S", "C1"};
const std::vector<const char*> Plugin303::kPatternWinkBounce = {
    "C1 A", "-", "C1", "C2 S", "D#1", "-", "C1 A", "G0", "-", "C1", "A#0 S", "C1", "C1 A", "-", "D#1 S", "F1"};
const std::vector<const char*> Plugin303::kPatternBeltramDrive = {
    "C1 A", "C1", "C1 A", "C1", "C1 A", "C1", "C1", "C1 A", "C1", "C1 A", "C1", "C1", "C1 A", "C1", "C#1 S", "C1"};
const std::vector<const char*> Plugin303::kPatternBeltramRush = {
    "C1 A", "C2", "C1", "C#2 S", "C1", "G1", "C1 A", "C2", "C1", "C#1", "C1 A", "D#2 S", "C2", "C1", "G1 A", "C2"};
const std::vector<const char*> Plugin303::kPatternChicago = {
    "C1", "C1 S", "C2", "~", "A#0 S", "C1", "-", "C1 A", "D#1 S", "F1", "~", "C1", "G0 S", "C1", "C2 A", "-"};
const std::vector<const char*> Plugin303::kPatternTriplet = {
    "C1 A", "C1", "G1", "C1 A", "C2 S", "A#1", "C1 A", "C1", "D#1 S", "F1 A", "C1", "G1", "C1", "C1", "C1", "C1"};

MPC_PLUGIN_ENTRY(Plugin303)
