// Preview instruments (PreviewSynth::setInstrument): each instrument renders clean, in tune,
// releases, matches loudness, stays within the CPU budget, and switching instruments leaves
// sounding notes alone. The soft piano must stay sample-identical to the original tone.
#include "hs_test.h"

#include "engine/Instruments.h"
#include "engine/PreviewSynth.h"
#include "engine/instruments/PianoSampleBank.h"
#include "engine/instruments/Wavetables.h"

#include "HumScribeData.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <chrono>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

using humscribe::Instrument;
using humscribe::engine::PreviewSynth;
namespace ins = humscribe::engine::instruments;

namespace
{
constexpr int kBlock = 512;

std::shared_ptr<ins::PianoSampleBank> readyBank()
{
    auto bank = ins::PianoSampleBank::acquire();
    bank->waitUntilReady (30000);
    return bank;
}

std::string nameOf (int instrument) { return humscribe::instrumentName ((Instrument) instrument); }

struct Render
{
    std::vector<float> audio;
    int activeAtEnd = 0;
};

/** Plays one note: on at 0, off after holdSeconds, rendered for totalSeconds in 512-sample blocks. */
Render renderNote (int instrument, int pitch, float velocity, double fs, double holdSeconds, double totalSeconds)
{
    PreviewSynth synth;
    synth.prepare (fs);
    synth.setInstrument (instrument);
    synth.noteOn (0, pitch, velocity, false);

    Render r;
    const int total = (int) (totalSeconds * fs), offAt = (int) (holdSeconds * fs);
    r.audio.assign ((size_t) total, 0.0f);
    bool off = false;
    for (int pos = 0; pos < total;)
    {
        if (! off && pos >= offAt)
        {
            synth.noteOff (0, pitch);
            off = true;
        }
        int n = std::min (kBlock, total - pos);
        if (! off && pos + n > offAt)
            n = offAt - pos;   // note-off exactly at offAt
        synth.render (r.audio.data() + pos, n);
        pos += n;
    }
    r.activeAtEnd = synth.getNumActiveVoices();
    return r;
}

double rmsOf (const std::vector<float>& x, size_t from, size_t to)
{
    double s = 0.0;
    to = std::min (to, x.size());
    for (size_t i = from; i < to; ++i)
        s += (double) x[i] * x[i];
    return to > from ? std::sqrt (s / (double) (to - from)) : 0.0;
}

double peakOf (const std::vector<float>& x, size_t from = 0, size_t to = (size_t) -1)
{
    double p = 0.0;
    to = std::min (to, x.size());
    for (size_t i = from; i < to; ++i)
        p = std::max (p, (double) std::abs (x[i]));
    return p;
}

bool allFinite (const std::vector<float>& x)
{
    for (float v : x)
        if (! std::isfinite (v))
            return false;
    return true;
}

/** Magnitude of the Hann-windowed DFT of x[from, from + n) at frequency hz. */
double dftMag (const std::vector<float>& x, size_t from, size_t n, double fs, double hz)
{
    const std::complex<double> step = std::polar (1.0, -2.0 * 3.141592653589793 * hz / fs);
    std::complex<double> w (1.0, 0.0), acc (0.0, 0.0);
    for (size_t i = 0; i < n; ++i)
    {
        const double hann = 0.5 - 0.5 * std::cos (2.0 * 3.141592653589793 * (double) i / (double) (n - 1));
        acc += (double) x[from + i] * hann * w;
        w *= step;
        if ((i & 1023) == 1023)
            w /= std::abs (w);   // keep the rotating phasor on the unit circle
    }
    return std::abs (acc);
}

/** Fundamental in cents relative to `expectedHz`: strongest spectral peak within +-60 cents. */
double measureCents (const std::vector<float>& x, size_t from, size_t n, double fs, double expectedHz)
{
    double best = 0.0, bestCents = 0.0;
    for (double c = -60.0; c <= 60.0; c += 2.0)
    {
        const double m = dftMag (x, from, n, fs, expectedHz * std::pow (2.0, c / 1200.0));
        if (m > best) { best = m; bestCents = c; }
    }
    const double centre = bestCents;
    for (double c = centre - 2.0; c <= centre + 2.0; c += 0.1)
    {
        const double m = dftMag (x, from, n, fs, expectedHz * std::pow (2.0, c / 1200.0));
        if (m > best) { best = m; bestCents = c; }
    }
    return bestCents;
}

double midiHz (int pitch) { return 440.0 * std::pow (2.0, (pitch - 69) / 12.0); }

void writeWav (const std::string& name, const std::vector<float>& x, double fs)
{
    const auto dir = juce::File (HS_TEST_OUTPUT_DIR).getChildFile ("instruments");
    dir.createDirectory();
    const auto file = dir.getChildFile (name);
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    if (stream == nullptr)
        return;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (fs)
                                                   .withNumChannels (1).withBitsPerSample (16));
    if (writer == nullptr)
        return;
    const float* ch[] = { x.data() };
    writer->writeFromFloatArrays (ch, 1, (int) x.size());
}

// Which test pitches lie in each instrument's playing range (A3, C5, G6).
bool inRange (int instrument, int pitch)
{
    switch ((Instrument) instrument)
    {
        case Instrument::Guitar: return pitch <= 84;   // a guitar stops around C6
        case Instrument::Flute:  return pitch >= 60;   // a flute starts at C4
        default:                 return true;
    }
}
} // namespace

//==============================================================================
HS_TEST (instruments_piano_samples_decode)
{
    const auto start = std::chrono::steady_clock::now();
    auto bank = ins::PianoSampleBank::acquire();
    const bool ok = bank->waitUntilReady (30000);
    const double waited = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    HS_REQUIRE (ok);
    HS_CHECK (! bank->hasFailed());
    HS_CHECK (bank->getNumRegions() == 66);
    HS_METRIC ("piano_decode_seconds", bank->getDecodeSeconds());
    HS_METRIC ("piano_wait_seconds", waited);
    HS_METRIC ("piano_memory_mb", (double) bank->getMemoryBytes() / (1024.0 * 1024.0));

    int embedded = 0, bytes = 0;
    for (int i = 0; i < HumScribeData::namedResourceListSize; ++i)
    {
        const juce::String name (HumScribeData::namedResourceList[i]);
        if (name.startsWith ("piano_"))
        {
            int size = 0;
            HumScribeData::getNamedResource (HumScribeData::namedResourceList[i], size);
            ++embedded;
            bytes += size;
        }
    }
    HS_CHECK (embedded == 66);
    HS_CHECK (bytes < 8 * 1024 * 1024);
    HS_METRIC ("piano_embedded_mb", bytes / (1024.0 * 1024.0));

    // Every region decodes to a sensible length, and every key of both layers maps to one.
    for (int layer = 0; layer < 2; ++layer)
        for (int key = 0; key < 128; ++key)
        {
            const auto& r = bank->regionFor (layer, key);
            HS_CHECK (r.data != nullptr && r.length > 10000);
        }
}

HS_TEST (instruments_render_clean_and_release)
{
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
        {
            for (int pitch : { 45, 57, 72, 91 })
            {
                const auto r = renderNote (inst, pitch, 0.8f, fs, 1.0, 3.5);
                const auto& x = r.audio;
                const std::string what = nameOf (inst) + " pitch " + std::to_string (pitch) + " @" + std::to_string ((int) fs);
                const double rms = rmsOf (x, 0, (size_t) fs);
                HS_CHECK_MSG (allFinite (x), what);
                HS_CHECK_MSG (rms > 1.0e-3, what + " rms " + std::to_string (rms));
                HS_CHECK_MSG (peakOf (x) < 1.0, what + " peak " + std::to_string (peakOf (x)));
                // Released at 1.0 s: silent (and the voice freed) well before 3.5 s.
                HS_CHECK_MSG (peakOf (x, (size_t) (2.5 * fs)) < 1.0e-4, what + " tail " + std::to_string (peakOf (x, (size_t) (2.5 * fs))));
                HS_CHECK_MSG (r.activeAtEnd == 0, what);

                // Click-free start: the first millisecond rises gradually.
                HS_CHECK_MSG (peakOf (x, 0, (size_t) (0.0002 * fs)) < 0.05, what + " start");

                if (fs == 48000.0 && (pitch == 57 || pitch == 72))
                    writeWav (nameOf (inst) + "_" + std::to_string (pitch) + ".wav", x, fs);
            }
        }
    }
}

HS_TEST (instruments_acoustic_piano_uses_samples)
{
    // Once the samples are decoded the acoustic piano must not fall back to the soft piano tone.
    const auto bank = readyBank();
    const auto acoustic = renderNote ((int) Instrument::AcousticPiano, 60, 0.8f, 48000.0, 0.5, 0.5);
    const auto soft = renderNote ((int) Instrument::Piano, 60, 0.8f, 48000.0, 0.5, 0.5);
    double diff = 0.0;
    for (size_t i = 0; i < acoustic.audio.size(); ++i)
        diff = std::max (diff, (double) std::abs (acoustic.audio[i] - soft.audio[i]));
    HS_CHECK (diff > 0.01);
}

HS_TEST (instruments_release_time)
{
    // Time from note-off until the output stays below -80 dBFS (1e-4).
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    const double fs = 48000.0;
    for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
    {
        const auto r = renderNote (inst, 60, 0.8f, fs, 1.0, 3.0);
        size_t last = 0;
        for (size_t i = 0; i < r.audio.size(); ++i)
            if (std::abs (r.audio[i]) >= 1.0e-4f)
                last = i;
        const double releaseSeconds = (double) last / fs - 1.0;
        HS_METRIC (("release_s_" + nameOf (inst)).c_str(), releaseSeconds);
        HS_CHECK (releaseSeconds < 1.0);
    }
}

HS_TEST (instruments_pitch_accuracy)
{
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
        {
            for (int pitch : { 57, 72, 91 })
            {
                if (! inRange (inst, pitch))
                    continue;
                const auto r = renderNote (inst, pitch, 0.8f, fs, 1.4, 1.4);
                const double cents = measureCents (r.audio, (size_t) (0.2 * fs), (size_t) (1.0 * fs), fs, midiHz (pitch));
                const std::string what = nameOf (inst) + " pitch " + std::to_string (pitch) + " @" + std::to_string ((int) fs)
                                         + ": " + std::to_string (cents) + " cents";
                if (fs == 48000.0)
                    HS_METRIC (("cents_" + nameOf (inst) + "_" + std::to_string (pitch)).c_str(), cents);
                HS_CHECK_MSG (std::abs (cents) <= 10.0, what);
            }
        }
    }
}

HS_TEST (instruments_loudness_matches)
{
    // RMS of the first second of a held note (velocity 0.8), averaged in dB over A3 and C5,
    // compared with the soft piano.
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    const double fs = 48000.0;
    double levels[humscribe::kNumInstruments] {};
    for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
    {
        double db = 0.0;
        for (int pitch : { 57, 72 })
        {
            const auto r = renderNote (inst, pitch, 0.8f, fs, 1.0, 1.0);
            db += 0.5 * 20.0 * std::log10 (rmsOf (r.audio, 0, r.audio.size()) + 1.0e-12);
        }
        levels[inst] = db;
    }
    const double reference = levels[(int) Instrument::Piano];
    for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
    {
        HS_METRIC (("rms_db_" + nameOf (inst)).c_str(), levels[inst]);
        HS_CHECK_MSG (std::abs (levels[inst] - reference) <= 3.0,
                      nameOf (inst) + " differs by " + std::to_string (levels[inst] - reference) + " dB");
    }
}

HS_TEST (instruments_velocity_changes_level)
{
    // Soft (0.3) vs loud (0.9) notes: every instrument responds like the soft piano (about 6 dB).
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
    {
        const auto soft = renderNote (inst, 60, 0.3f, 48000.0, 1.0, 1.0);
        const auto loud = renderNote (inst, 60, 0.9f, 48000.0, 1.0, 1.0);
        const double db = 20.0 * std::log10 (rmsOf (loud.audio, 0, loud.audio.size()) / rmsOf (soft.audio, 0, soft.audio.size()));
        HS_METRIC (("velocity_range_db_" + nameOf (inst)).c_str(), db);
        HS_CHECK_MSG (db > 4.0 && db < 12.0, nameOf (inst) + " " + std::to_string (db) + " dB");
    }
}

HS_TEST (instruments_cpu_16_voices)
{
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    const double fs = 48000.0;
    const double budgetUs = 1.0e6 * kBlock / fs;
    double worst = 0.0;
    for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
    {
        PreviewSynth synth;
        synth.prepare (fs);
        synth.setInstrument (inst);
        for (int k = 0; k < 16; ++k)
            synth.noteOn (0, 45 + 2 * k, 0.8f, false);

        std::vector<float> buffer (kBlock);
        const int blocks = 90;   // ~1 s: every voice is still sounding (checked below)
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            synth.render (buffer.data(), kBlock);
        }
        const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count() / blocks;
        const double percent = 100.0 * us / budgetUs;
        HS_CHECK_MSG (synth.getNumActiveVoices() == 16, nameOf (inst));
        HS_METRIC (("cpu_percent_16_voices_" + nameOf (inst)).c_str(), percent);
        worst = std::max (worst, percent);
    }
    HS_METRIC ("cpu_percent_16_voices_worst", worst);
    HS_CHECK (worst < 20.0);
}

HS_TEST (instruments_switch_while_sounding)
{
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    const double fs = 48000.0;
    const int half = 24000;

    for (int first = 0; first < humscribe::kNumInstruments; ++first)
    {
        const int second = (first + 3) % humscribe::kNumInstruments;

        // A: note 1 with `first`, switch, note 2 with `second`.   B: note 1 only, no switch.
        PreviewSynth a, b;
        a.prepare (fs);
        b.prepare (fs);
        a.setInstrument (first);
        b.setInstrument (first);
        a.noteOn (0, 60, 0.8f, false);
        b.noteOn (0, 60, 0.8f, false);

        std::vector<float> outA ((size_t) half * 2, 0.0f), outB ((size_t) half * 2, 0.0f);
        a.render (outA.data(), half);
        b.render (outB.data(), half);
        a.setInstrument (second);
        b.render (outB.data() + half, half);

        // Switching alone must not touch the sounding note.
        std::vector<float> switched ((size_t) half, 0.0f);
        PreviewSynth a2;   // same as A without the second note
        a2.prepare (fs);
        a2.setInstrument (first);
        a2.noteOn (0, 60, 0.8f, false);
        std::vector<float> scratch ((size_t) half, 0.0f);
        a2.render (scratch.data(), half);
        a2.setInstrument (second);
        a2.render (switched.data(), half);
        double maxDiff = 0.0;
        for (int i = 0; i < half; ++i)
            maxDiff = std::max (maxDiff, (double) std::abs (switched[(size_t) i] - outB[(size_t) (half + i)]));
        HS_CHECK_MSG (maxDiff == 0.0, nameOf (first) + " changed after switching: " + std::to_string (maxDiff));

        // The new note uses the new instrument: A - B equals that note played alone (same age
        // counter, so the same noise seed) with the second instrument.
        a.noteOn (0, 67, 0.8f, false);
        a.render (outA.data() + half, half);

        PreviewSynth c;
        c.prepare (fs);
        c.setInstrument (first);
        c.noteOn (0, 60, 0.8f, false);   // consumes the same age counter value as note 1
        c.reset();
        c.setInstrument (second);
        c.noteOn (0, 67, 0.8f, false);
        std::vector<float> outC ((size_t) half, 0.0f);
        c.render (outC.data(), half);

        double diff = 0.0, ref = 0.0;
        for (int i = 0; i < half; ++i)
        {
            const double d = (double) outA[(size_t) (half + i)] - outB[(size_t) (half + i)];
            diff = std::max (diff, std::abs (d - outC[(size_t) i]));
            ref = std::max (ref, std::abs ((double) outC[(size_t) i]));
        }
        HS_CHECK_MSG (ref > 1.0e-3 && diff < 1.0e-5,
                      nameOf (first) + " -> " + nameOf (second) + " new note mismatch " + std::to_string (diff));
    }
}

HS_TEST (instruments_soft_piano_identical_to_original)
{
    // Reference: the original PreviewSynth pitched-note code (before the instruments existed).
    const double fs = 44100.0;
    const double twoPi = 6.283185307179586;
    auto coef = [&] (double s) { return (float) std::exp (-1.0 / (std::max (1.0e-4, s) * fs)); };
    const float attackStep = (float) (1.0 / (0.006 * fs)), decay = coef (0.35), release = coef (0.07);

    const int pitch = 64;
    const float velocity = 0.7f;
    const float tilt = std::clamp (1.0f - (float) (pitch - 60) * 0.006f, 0.7f, 1.25f);
    const float gain = 0.16f * (0.2f + 0.8f * velocity) * tilt;
    const double phaseInc = twoPi * std::min (440.0 * std::pow (2.0, (pitch - 69) / 12.0), fs * 0.45) / fs;

    const int total = 44100, offAt = 13000;
    std::vector<float> expected ((size_t) total, 0.0f);
    double phase = 0.0;
    float env = 0.0f;
    int stage = 0;
    for (int i = 0; i < total; ++i)
    {
        if (i == offAt) stage = 2;
        if (stage == 0) { env += attackStep; if (env >= 1.0f) { env = 1.0f; stage = 1; } }
        else if (stage == 1) env = 0.55f + (env - 0.55f) * decay;
        else { env *= release; if (env < 1.0e-4f) break; }
        const double s = std::sin (phase), c = std::cos (phase);
        const double h2 = 2.0 * s * c, h3 = s * (3.0 - 4.0 * s * s);
        expected[(size_t) i] += gain * env * (float) (s + 0.28 * h2 + 0.08 * h3);
        phase += phaseInc;
        if (phase >= twoPi) phase -= twoPi;
    }

    PreviewSynth synth;
    synth.prepare (fs);
    synth.setInstrument ((int) Instrument::Piano);
    synth.noteOn (0, pitch, velocity, false);
    std::vector<float> got ((size_t) total, 0.0f);
    synth.render (got.data(), offAt);
    synth.noteOff (0, pitch);
    synth.render (got.data() + offAt, total - offAt);

    double maxDiff = 0.0;
    for (int i = 0; i < total; ++i)
        maxDiff = std::max (maxDiff, (double) std::abs (got[(size_t) i] - expected[(size_t) i]));
    HS_METRIC ("soft_piano_max_diff", maxDiff);
    HS_CHECK (maxDiff == 0.0);
}

HS_TEST (instruments_wavetables_band_limited)
{
    // A G7 (3136 Hz) from every table at 44.1 kHz: energy away from the harmonics (aliases) must
    // be at least 80 dB below the fundamental.
    const auto& set = ins::WavetableSet::get();
    const double fs = 44100.0, hz = 3135.96;
    const ins::Wavetable* tables[] = { &set.bowed, &set.flute, &set.reed };
    for (const auto* t : tables)
    {
        const int level = t->levelFor (hz, std::min (0.42 * fs, 18000.0), 1.0);
        std::vector<float> x (32768);
        double phase = 0.0;
        for (auto& v : x)
        {
            v = t->read (level, phase);
            phase += hz / fs;
            if (phase >= 1.0) phase -= 1.0;
        }
        const double fundamental = dftMag (x, 0, x.size(), fs, hz);
        double worstAlias = 0.0;
        for (double f = 100.0; f < 0.5 * fs; f += 37.0)
        {
            const double k = f / hz;
            if (std::abs (k - std::round (k)) * hz < 60.0)
                continue;   // harmonic (and its window main lobe)
            worstAlias = std::max (worstAlias, dftMag (x, 0, x.size(), fs, f));
        }
        const double db = 20.0 * std::log10 (worstAlias / fundamental + 1.0e-20);
        HS_METRIC ("wavetable_alias_db", db);
        HS_CHECK (db < -80.0);
    }
}

HS_TEST (instruments_hostile_rates_and_polyphony)
{
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    for (double fs : { 8000.0, 22050.0, 192000.0 })
    {
        for (int inst = 0; inst < humscribe::kNumInstruments; ++inst)
        {
            PreviewSynth synth;
            synth.prepare (fs);
            synth.setInstrument (inst);
            // 30 notes on 24 voices, the whole MIDI range: voices are stolen, nothing breaks.
            for (int k = 0; k < 30; ++k)
                synth.noteOn (0, k * 4, 1.0f, false);
            HS_CHECK (synth.getNumActiveVoices() <= PreviewSynth::kNumVoices);
            std::vector<float> x ((size_t) (fs * 0.5), 0.0f);
            for (size_t pos = 0; pos < x.size(); pos += kBlock)
                synth.render (x.data() + pos, (int) std::min<size_t> (kBlock, x.size() - pos));
            const std::string what = nameOf (inst) + " @" + std::to_string ((int) fs);
            HS_CHECK_MSG (allFinite (x), what);
            HS_CHECK_MSG (peakOf (x) < 8.0, what + " peak " + std::to_string (peakOf (x)));
            synth.allNotesOff();
            std::vector<float> tail ((size_t) (fs * 2.0), 0.0f);
            for (size_t pos = 0; pos < tail.size(); pos += kBlock)
                synth.render (tail.data() + pos, (int) std::min<size_t> (kBlock, tail.size() - pos));
            HS_CHECK_MSG (synth.getNumActiveVoices() == 0, what);
        }
    }
}

HS_TEST (instruments_piano_loop_is_seamless)
{
    // Looped samples (both layers) held for 12 s, i.e. through many loop jumps, must not click.
    // A click is a sample-to-sample step far above the local RMS step (+-25 ms around it);
    // for smooth audio the ratio stays around 2..4.
    const auto bank = readyBank();   // keep the shared samples alive for the whole test
    const double fs = 48000.0;
    double worst = 0.0;
    for (int pitch : { 21, 33, 45, 60 })
    {
        for (float velocity : { 0.4f, 0.95f })
        {
            const auto r = renderNote ((int) Instrument::AcousticPiano, pitch, velocity, fs, 12.0, 12.0);
            const auto& x = r.audio;
            HS_CHECK (rmsOf (x, x.size() - (size_t) fs, x.size()) > 1.0e-5);   // still sounding at 12 s

            std::vector<double> prefix (x.size() + 1, 0.0);
            for (size_t i = 1; i < x.size(); ++i)
            {
                const double d = (double) x[i] - x[i - 1];
                prefix[i + 1] = prefix[i] + d * d;
            }
            const size_t half = (size_t) (0.025 * fs);
            for (size_t i = (size_t) (0.5 * fs); i + half < x.size(); ++i)
            {
                const double localRms = std::sqrt ((prefix[i + half] - prefix[i - half]) / (double) (2 * half));
                const double d = std::abs ((double) x[i] - x[i - 1]);
                if (localRms > 1.0e-7)
                    worst = std::max (worst, d / localRms);
            }
        }
    }
    HS_METRIC ("piano_loop_worst_step_over_local_rms", worst);
    HS_CHECK (worst < 8.0);
}
