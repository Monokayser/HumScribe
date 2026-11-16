// Voice engines of the preview instruments (everything except the original "Soft Piano" tone and
// the drums, which stay in PreviewSynth). Each voice is a plain struct with no heap memory of its
// own: start() sets it up, render() adds samples and returns false once the voice is silent.
// All of it runs on the audio thread: no allocation, locks or I/O.
#pragma once

#include "DspUtils.h"
#include "PianoSampleBank.h"
#include "Wavetables.h"

namespace humscribe::engine::instruments
{

/** Rate-dependent constants shared by all voices of one synth (computed in PreviewSynth::prepare). */
struct InstrumentSetup
{
    double sampleRate = 44100.0;
    double maxHarmonicHz = 18000.0;      // highest partial an oscillator may produce
    const WavetableSet* tables = nullptr;

    BiquadCoefs violinBody[6];
    BiquadCoefs violinBowNoise;
    BiquadCoefs guitarBody[3];
    BiquadCoefs fluteAirHigh;
    BiquadCoefs reedAirHigh;

    float attack1ms = 1.0f;              // per-sample step of a 1 ms linear ramp

    void prepare (double fs);
};

//==============================================================================
/** Acoustic Piano: plays the recorded samples (up to two velocity layers crossfaded). */
struct SampledPianoVoice
{
    struct Reader
    {
        const PianoSampleBank::Region* region = nullptr;
        double pos = 0.0, inc = 1.0;
        float weight = 0.0f;
    };

    Reader readers[2];
    int numReaders = 0;
    float env = 0.0f, attackStep = 1.0f, releaseCoef = 0.999f;
    bool released = false, attacking = true;

    void start (const InstrumentSetup& s, const PianoSampleBank& bank, int pitch, float velocity) noexcept;
    void release() noexcept { released = true; }
    bool render (float* out, int numSamples, float gain) noexcept;
    float level() const noexcept { return env; }
};

//==============================================================================
/** Guitar: extended Karplus-Strong (two detuned string polarisations, tuned loss and all-pass
    filters, pick-position comb on the excitation) through body resonances. */
struct GuitarVoice
{
    struct String
    {
        float* line = nullptr;
        int length = 0, index = 0;
        float lossG = 0.99f, lossB = 0.2f, lossState = 0.0f;
        float apCoef = 0.0f, apX1 = 0.0f, apY1 = 0.0f;
        float releaseG = 0.9f;
        double omega = 0.0;
    };

    String strings[2];
    float mixB = 0.35f;
    Biquad body[3];
    float env = 0.0f, attack = 0.0f, follower = 0.0f, releaseCoef = 0.999f, followerK = 0.001f;
    bool released = false;

    /** delay memory: two buffers of maxLength floats each, owned by the synth. */
    void start (const InstrumentSetup& s, float* memoryA, float* memoryB, int maxLength,
                double hz, float velocity, Noise& noise) noexcept;
    void release() noexcept;
    bool render (const InstrumentSetup& s, float* out, int numSamples, float gain) noexcept;
    float level() const noexcept { return follower * env * 4.0f; }

    static void tuneString (String& str, double fs, double hz, double t60, double brightHz, int maxLength) noexcept;
};

//==============================================================================
/** Common modulation state for the sustained (wavetable) instruments. */
struct Vibrato
{
    double phase = 0.0, inc = 0.0;       // LFO phase (radians) and step
    int delay = 0;                       // samples before it starts
    float fade = 0.0f, fadeStep = 0.0f;  // fade-in after the delay
    float depthCents = 0.0f;

    void setup (double fs, double rateHz, double delaySeconds, double fadeSeconds, float cents) noexcept;
    /** Returns the current LFO value (-1..1) scaled by the fade, and advances one sample. */
    float next() noexcept;
};

/** Violin: band-limited bowed-string wave, delayed vibrato, bow noise, body formants. */
struct ViolinVoice
{
    double phase = 0.0, baseInc = 0.0;
    int level = 0;
    Vibrato vibrato;
    float jitter = 0.0f, jitterTarget = 0.0f; int jitterCountdown = 0;
    float amp = 0.0f, ampTarget = 1.0f, attackK = 0.001f, releaseCoef = 0.999f;
    float bright = 0.0f, brightTarget = 0.5f, brightK = 0.001f, lp1 = 0.0f, lp2 = 0.0f;
    float bowNoise = 0.0f;
    Biquad body[6], noiseFilter;
    bool released = false;

    void start (const InstrumentSetup& s, double hz, float velocity, Noise& noise) noexcept;
    void release() noexcept { released = true; }
    bool render (const InstrumentSetup& s, float* out, int numSamples, float gain, Noise& noise) noexcept;
    float levelNow() const noexcept { return amp; }
};

/** Flute: nearly sinusoidal tone, breath noise (tonal and airy), chiff, soft attack, delayed vibrato. */
struct FluteVoice
{
    double phase = 0.0, baseInc = 0.0;
    int level = 0;
    Vibrato vibrato;
    float scoop = 0.0f, scoopCoef = 0.999f;     // small pitch rise at the attack (cents)
    float amp = 0.0f, attackK = 0.001f, releaseCoef = 0.999f;
    float chiff = 0.0f, chiffCoef = 0.999f;
    float breath = 0.0f, toneK = 0.5f, tone = 0.0f;
    BiquadCoefs breathBand;                     // depends on the note: per voice
    Biquad breathFilter, airFilter;
    bool released = false;

    void start (const InstrumentSetup& s, double hz, float velocity) noexcept;
    void release() noexcept { released = true; }
    bool render (const InstrumentSetup& s, float* out, int numSamples, float gain, Noise& noise) noexcept;
    float levelNow() const noexcept { return amp; }
};

/** Harmonium: two slightly detuned free reeds, bellows swell and wobble, pressure-dependent brightness. */
struct HarmoniumVoice
{
    double phaseA = 0.0, phaseB = 0.0, incA = 0.0, incB = 0.0;
    int level = 0;
    double wobblePhase = 0.0, wobbleInc = 0.0;
    float amp = 0.0f, attackK = 0.001f, releaseCoef = 0.999f;
    float swell = 0.0f, swellK = 0.0001f;
    float lp = 0.0f, lpMinK = 0.1f, lpMaxK = 0.5f;
    float air = 0.0f;
    Biquad airFilter;
    bool released = false;

    void start (const InstrumentSetup& s, double hz, float velocity, Noise& noise) noexcept;
    void release() noexcept { released = true; }
    bool render (const InstrumentSetup& s, float* out, int numSamples, float gain, Noise& noise) noexcept;
    float levelNow() const noexcept { return amp; }
};

} // namespace humscribe::engine::instruments
