#include "PreviewSynth.h"

#include "Instruments.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

namespace humscribe::engine
{

namespace
{
    constexpr double kTwoPi = 6.283185307179586;
    constexpr float kSustain = 0.55f;
    constexpr float kSilence = 1.0e-4f;

    constexpr int kAcoustic = (int) Instrument::AcousticPiano;
    constexpr int kSoftPiano = (int) Instrument::Piano;
    constexpr int kGuitar = (int) Instrument::Guitar;
    constexpr int kViolin = (int) Instrument::Violin;
    constexpr int kFlute = (int) Instrument::Flute;
    constexpr int kHarmonium = (int) Instrument::Harmonium;

    // Output gain per instrument, calibrated so that a held note at the same velocity has about the
    // same RMS level as the soft piano (measured by test_instruments: loudness_matches).
    constexpr float kInstrumentGain[kNumInstruments] = {
        0.49f,    // Acoustic Piano
        0.16f,    // Soft Piano (the original value)
        0.30f,    // Guitar
        0.124f,   // Violin
        0.16f,    // Flute
        0.48f,    // Harmonium
    };

    // Lowest pitch the guitar delay lines must hold at any sample rate.
    constexpr double kLowestStringHz = 20.0;
}

void PreviewSynth::prepare (double newSampleRate) noexcept
{
    sampleRate = (newSampleRate > 1000.0 && std::isfinite (newSampleRate)) ? newSampleRate : 44100.0;
    attackStep = (float) (1.0 / (0.006 * sampleRate));   // 6 ms linear attack: no click
    decayCoef = coefFor (0.35);
    releaseCoef = coefFor (0.07);

    // Everything the instruments need is allocated here, never on the audio thread.
    try
    {
        setup.prepare (sampleRate);
        stringMemoryPerString = (int) std::ceil (sampleRate / kLowestStringHz) + 8;
        stringMemory.assign ((size_t) kNumVoices * 2 * (size_t) stringMemoryPerString, 0.0f);
        if (pianoBank == nullptr)
            pianoBank = instruments::PianoSampleBank::acquire();
        prepared = true;
    }
    catch (...)
    {
        prepared = false;   // out of memory: every instrument falls back to the soft piano
    }
    reset();
}

void PreviewSynth::reset() noexcept
{
    for (auto& v : voices)
        v = Voice {};
}

float PreviewSynth::coefFor (double seconds) const noexcept
{
    return (float) std::exp (-1.0 / (std::max (1.0e-4, seconds) * sampleRate));
}

float PreviewSynth::nextNoise() noexcept
{
    // xorshift32: cheap, allocation-free white noise in -1..1
    noiseState ^= noiseState << 13;
    noiseState ^= noiseState >> 17;
    noiseState ^= noiseState << 5;
    return (float) ((double) noiseState * (2.0 / 4294967295.0) - 1.0);
}

PreviewSynth::DrumType PreviewSynth::drumTypeFor (int pitch) noexcept
{
    switch (pitch)
    {
        case 35: case 36:                                  return DrumType::Kick;
        case 37: case 38: case 40:                         return DrumType::Snare;
        case 39:                                           return DrumType::Clap;
        case 42: case 44:                                  return DrumType::ClosedHat;
        case 46:                                           return DrumType::OpenHat;
        case 41: case 43: case 45: case 47: case 48: case 50: return DrumType::Tom;
        case 49: case 51: case 52: case 53: case 55: case 57: case 59: return DrumType::Cymbal;
        default:                                           return DrumType::Perc;
    }
}

PreviewSynth::Voice& PreviewSynth::allocateVoice() noexcept
{
    for (auto& v : voices)
        if (! v.active)
            return v;

    // Steal the quietest voice, preferring released ones, so the cut is as small as possible.
    Voice* best = &voices[0];
    float bestScore = 1.0e9f;
    for (auto& v : voices)
    {
        const float level = v.drum == DrumType::None ? voiceLevel (v) : std::max (v.toneEnv, v.noiseEnv);
        const float score = level + (v.drum == DrumType::None && v.stage == 2 ? 0.0f : 1.0f);
        if (score < bestScore)
        {
            bestScore = score;
            best = &v;
        }
    }
    return *best;
}

void PreviewSynth::noteOn (int channel, int pitch, float velocity, bool drum, int autoReleaseSamples) noexcept
{
    pitch = std::clamp (pitch, 0, 127);
    velocity = std::isfinite (velocity) ? std::clamp (velocity, 0.0f, 1.0f) : 0.8f;

    // Re-triggering a sounding pitched note: release the old one first (no doubled voices).
    if (! drum)
        noteOff (channel, pitch);

    auto& v = allocateVoice();
    v = Voice {};
    v.active = true;
    v.channel = channel;
    v.pitch = pitch;
    v.age = ++ageCounter;
    v.autoRelease = autoReleaseSamples;

    if (drum)
    {
        v.gain = 0.55f * (0.25f + 0.75f * velocity);
        startDrum (v, pitch);
    }
    else if (startInstrument (v, velocity); v.instrument != kSoftPiano)
    {
        v.drum = DrumType::None;
    }
    else
    {
        v.drum = DrumType::None;
        // Equal-loudness-ish tilt: very low notes a bit louder, very high a bit softer.
        const float tilt = std::clamp (1.0f - (float) (pitch - 60) * 0.006f, 0.7f, 1.25f);
        v.gain = 0.16f * (0.2f + 0.8f * velocity) * tilt;
        const double hz = 440.0 * std::pow (2.0, (pitch - 69) / 12.0);
        v.phaseInc = kTwoPi * std::min (hz, sampleRate * 0.45) / sampleRate;
    }
}

void PreviewSynth::startDrum (Voice& v, int pitch) noexcept
{
    v.drum = drumTypeFor (pitch);
    v.attack = 0.0f;
    v.attackInc = (float) (1.0 / (0.0008 * sampleRate));   // < 1 ms ramp keeps the attack crisp but click-free
    v.toneEnv = 1.0f;
    v.noiseEnv = 1.0f;

    auto setTone = [&] (double startHz, double endHz, double sweepSeconds, double decaySeconds, float amount)
    {
        v.freq = startHz;
        v.freqEnd = endHz;
        v.freqCoef = std::exp (std::log (endHz / startHz) / std::max (1.0, sweepSeconds * sampleRate));
        v.toneCoef = coefFor (decaySeconds);
        v.toneAmt = amount;
    };

    auto setNoise = [&] (double decaySeconds, float amount, double highPassHz)
    {
        v.noiseCoef = coefFor (decaySeconds);
        v.noiseAmt = amount;
        v.hpCoef = (float) (1.0 - std::exp (-kTwoPi * std::min (highPassHz, sampleRate * 0.45) / sampleRate));
    };

    switch (v.drum)
    {
        case DrumType::Kick:      setTone (150.0, 48.0, 0.06, 0.22, 1.0f);  setNoise (0.004, 0.25f, 2000.0); break;
        case DrumType::Snare:     setTone (190.0, 170.0, 0.03, 0.07, 0.5f); setNoise (0.13, 0.7f, 1500.0); break;
        case DrumType::Clap:      setTone (900.0, 900.0, 1.0, 0.01, 0.0f);  setNoise (0.11, 0.8f, 1100.0); break;
        case DrumType::ClosedHat: setTone (1.0, 1.0, 1.0, 0.001, 0.0f);     setNoise (0.035, 0.45f, 7000.0); break;
        case DrumType::OpenHat:   setTone (1.0, 1.0, 1.0, 0.001, 0.0f);     setNoise (0.28, 0.4f, 6500.0); break;
        case DrumType::Cymbal:    setTone (1.0, 1.0, 1.0, 0.001, 0.0f);     setNoise (0.75, 0.35f, 5000.0); break;
        case DrumType::Tom:
        {
            const double hz = 80.0 + (double) std::clamp (pitch - 41, 0, 9) * 16.0;
            setTone (hz * 1.4, hz, 0.08, 0.2, 0.9f);
            setNoise (0.01, 0.15f, 2500.0);
            break;
        }
        case DrumType::Perc:
        case DrumType::None:
        default:
        {
            const double hz = 300.0 + (double) (pitch % 24) * 40.0;
            setTone (hz, hz * 0.9, 0.03, 0.06, 0.6f);
            setNoise (0.02, 0.3f, 3000.0);
            break;
        }
    }
}

void PreviewSynth::noteOff (int channel, int pitch) noexcept
{
    for (auto& v : voices)
        if (v.active && v.drum == DrumType::None && v.channel == channel && v.pitch == pitch && v.stage < 2)
            releaseVoice (v);
}

void PreviewSynth::allNotesOff() noexcept
{
    for (auto& v : voices)
        if (v.active && v.drum == DrumType::None && v.stage < 2)
            releaseVoice (v);
}

int PreviewSynth::getNumActiveVoices() const noexcept
{
    int n = 0;
    for (const auto& v : voices)
        n += v.active ? 1 : 0;
    return n;
}

void PreviewSynth::render (float* out, int numSamples) noexcept
{
    if (out == nullptr || numSamples <= 0)
        return;

    const juce::ScopedNoDenormals noDenormals;   // decaying filter and string states

    for (auto& v : voices)
    {
        if (! v.active)
            continue;

        if (v.drum != DrumType::None)
            renderDrum (v, out, numSamples);
        else if (v.instrument == kSoftPiano)
            renderPitched (v, out, numSamples);
        else
            renderInstrument (v, out, numSamples);
    }
}

void PreviewSynth::renderPitched (Voice& v, float* out, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        if (v.autoRelease > 0 && --v.autoRelease == 0 && v.stage < 2)
            v.stage = 2;

        switch (v.stage)
        {
            case 0:
                v.env += attackStep;
                if (v.env >= 1.0f) { v.env = 1.0f; v.stage = 1; }
                break;
            case 1:
                v.env = kSustain + (v.env - kSustain) * decayCoef;
                break;
            default:
                v.env *= releaseCoef;
                if (v.env < kSilence) { v.active = false; return; }
                break;
        }

        // Fundamental plus two soft harmonics from one sin/cos pair.
        const double s = std::sin (v.phase), c = std::cos (v.phase);
        const double h2 = 2.0 * s * c;
        const double h3 = s * (3.0 - 4.0 * s * s);
        out[i] += v.gain * v.env * (float) (s + 0.28 * h2 + 0.08 * h3);

        v.phase += v.phaseInc;
        if (v.phase >= kTwoPi)
            v.phase -= kTwoPi;
    }
}

void PreviewSynth::renderDrum (Voice& v, float* out, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        if (v.attack < 1.0f)
            v.attack = std::min (1.0f, v.attack + v.attackInc);

        float sample = 0.0f;

        if (v.toneAmt > 0.0f)
        {
            sample += v.toneAmt * v.toneEnv * (float) std::sin (v.phase);
            v.phase += kTwoPi * v.freq / sampleRate;
            if (v.phase >= kTwoPi)
                v.phase -= kTwoPi;
            if ((v.freqCoef < 1.0 && v.freq > v.freqEnd) || (v.freqCoef > 1.0 && v.freq < v.freqEnd))
                v.freq *= v.freqCoef;
            v.toneEnv *= v.toneCoef;
        }

        if (v.noiseAmt > 0.0f)
        {
            const float n = nextNoise();
            v.lpState += v.hpCoef * (n - v.lpState);
            const float high = n - v.lpState;   // one-pole high-pass
            sample += v.noiseAmt * v.noiseEnv * high;
            v.noiseEnv *= v.noiseCoef;
        }

        out[i] += v.gain * v.attack * sample;

        if (v.toneEnv * v.toneAmt < kSilence && v.noiseEnv * v.noiseAmt < kSilence)
        {
            v.active = false;
            return;
        }
    }
}

void PreviewSynth::setInstrument (int instrumentIndex) noexcept
{
    // Only new notes read this: sounding voices keep the instrument stored in them.
    currentInstrument = std::clamp (instrumentIndex, 0, kNumInstruments - 1);
}

void PreviewSynth::startInstrument (Voice& v, float velocity) noexcept
{
    int instrument = currentInstrument;
    if (! prepared)
        instrument = kSoftPiano;
    // Until the samples are decoded (a fraction of a second after the first prepare), or if they
    // could not be decoded, the acoustic piano plays the soft piano tone instead of nothing.
    if (instrument == kAcoustic && (pianoBank == nullptr || ! pianoBank->isReady()))
        instrument = kSoftPiano;

    v.instrument = instrument;
    if (instrument == kSoftPiano)
        return;   // noteOn sets up the original tone

    const int index = (int) (&v - voices.data());
    v.noise.seed (0x9E3779B9u ^ (uint32_t) (v.age * 2654435761u) ^ ((uint32_t) v.pitch << 8));
    const double hz = 440.0 * std::pow (2.0, (v.pitch - 69) / 12.0);
    // Same gentle equal-loudness tilt as the soft piano for the modelled instruments; the
    // recorded piano keeps its natural balance across the keyboard.
    const float tilt = std::clamp (1.0f - (float) (v.pitch - 60) * 0.006f, 0.7f, 1.25f);
    const float dynamics = 0.2f + 0.8f * velocity;

    switch (instrument)
    {
        case kAcoustic:
            v.gain = kInstrumentGain[kAcoustic];
            v.piano.start (setup, *pianoBank, v.pitch, velocity);
            break;
        case kGuitar:
        {
            float* memory = stringMemory.data() + (size_t) index * 2 * (size_t) stringMemoryPerString;
            v.gain = kInstrumentGain[kGuitar] * dynamics * tilt;
            v.guitar.start (setup, memory, memory + stringMemoryPerString, stringMemoryPerString, hz, velocity, v.noise);
            break;
        }
        case kViolin:
            v.gain = kInstrumentGain[kViolin] * dynamics * tilt;
            v.violin.start (setup, hz, velocity, v.noise);
            break;
        case kFlute:
            v.gain = kInstrumentGain[kFlute] * dynamics * tilt;
            v.flute.start (setup, hz, velocity);
            break;
        case kHarmonium:
        default:
            v.instrument = kHarmonium;
            v.gain = kInstrumentGain[kHarmonium] * dynamics * tilt;
            v.harmonium.start (setup, hz, velocity, v.noise);
            break;
    }
}

void PreviewSynth::releaseVoice (Voice& v) noexcept
{
    v.stage = 2;
    switch (v.instrument)
    {
        case kAcoustic:  v.piano.release(); break;
        case kGuitar:    v.guitar.release(); break;
        case kViolin:    v.violin.release(); break;
        case kFlute:     v.flute.release(); break;
        case kHarmonium: v.harmonium.release(); break;
        default:         break;   // soft piano: stage 2 is its release
    }
}

float PreviewSynth::voiceLevel (const Voice& v) const noexcept
{
    switch (v.instrument)
    {
        case kAcoustic:  return v.piano.level();
        case kGuitar:    return v.guitar.level();
        case kViolin:    return v.violin.levelNow();
        case kFlute:     return v.flute.levelNow();
        case kHarmonium: return v.harmonium.levelNow();
        default:         return v.env;
    }
}

void PreviewSynth::renderInstrument (Voice& v, float* out, int numSamples) noexcept
{
    // Same auto-release timing as renderPitched: the release starts at sample autoRelease - 1.
    while (numSamples > 0)
    {
        if (v.autoRelease == 1)
        {
            v.autoRelease = 0;
            if (v.stage < 2)
                releaseVoice (v);
        }

        int span = numSamples;
        if (v.autoRelease > 1)
            span = std::min (span, v.autoRelease - 1);

        if (! renderInstrumentSpan (v, out, span))
        {
            v.active = false;
            return;
        }

        if (v.autoRelease > 1)
            v.autoRelease -= span;
        out += span;
        numSamples -= span;
    }
}

bool PreviewSynth::renderInstrumentSpan (Voice& v, float* out, int numSamples) noexcept
{
    switch (v.instrument)
    {
        case kAcoustic:  return v.piano.render (out, numSamples, v.gain);
        case kGuitar:    return v.guitar.render (setup, out, numSamples, v.gain);
        case kViolin:    return v.violin.render (setup, out, numSamples, v.gain, v.noise);
        case kFlute:     return v.flute.render (setup, out, numSamples, v.gain, v.noise);
        case kHarmonium: return v.harmonium.render (setup, out, numSamples, v.gain, v.noise);
        default:         return false;
    }
}

} // namespace humscribe::engine
