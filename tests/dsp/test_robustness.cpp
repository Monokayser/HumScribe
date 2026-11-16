// Hostile input, cancellation and long-clip performance for every DSP entry point.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Drums.h"
#include "hs/Tempo.h"
#include "hs/Voice.h"

#include <atomic>
#include <chrono>
#include <limits>
#include <thread>

using namespace hs_test;

namespace
{
    double seconds (std::chrono::steady_clock::time_point t0)
    {
        return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }

    /** Runs every analyze / decode / tempo entry point; checks outputs are finite and sane. */
    void runAll (const char* name, const float* data, size_t size, double sr)
    {
        const hs::AudioView view { data, size, sr };
        const auto t0 = std::chrono::steady_clock::now();
        const auto va = hs::analyzeVoice (view);
        const auto notes = hs::decodeVoice (va, {});
        const auto da = hs::analyzeDrums (view);
        const auto hits = hs::decodeDrums (da, {});
        const double bpm = hs::estimateTempo (view);
        std::printf ("    %-22s voice frames %6zu notes %3zu | drum hits %3zu notes %3zu | bpm %6.2f | %.0f ms\n", name,
                     va.numFrames(), notes.size(), da.hits.size(), hits.size(), bpm, 1000.0 * seconds (t0));

        HS_CHECK (va.voicedProb.size() == va.numFrames() && va.levelDb.size() == va.numFrames() && va.onsetStrength.size() == va.numFrames());
        for (size_t f = 0; f < va.numFrames(); ++f)
        {
            HS_CHECK (std::isfinite (va.midiPitch[f]) && std::isfinite (va.voicedProb[f]) && std::isfinite (va.levelDb[f]) && std::isfinite (va.onsetStrength[f]));
            if (! std::isfinite (va.midiPitch[f]))
                break;
        }
        for (const auto* list : { &notes, &hits })
            for (const auto& n : *list)
            {
                HS_CHECK (n.end > n.start && n.start >= 0.0 && std::isfinite (n.end));
                HS_CHECK (n.pitch >= 0 && n.pitch <= 127);
                HS_CHECK (n.velocity >= 0.0f && n.velocity <= 1.0f && n.confidence >= 0.0f && n.confidence <= 1.0f);
            }
        HS_CHECK (bpm == 0.0 || (bpm >= 60.0 && bpm <= 200.0));
    }
}

HS_TEST (robust_degenerate_inputs)
{
    runAll ("null view", nullptr, 0, 44100.0);
    float one = 0.5f;
    runAll ("1 sample", &one, 1, 44100.0);

    std::vector<float> fifty (2205, 0.0f);
    for (size_t i = 0; i < fifty.size(); ++i)
        fifty[i] = 0.3f * (float) std::sin (2.0 * kPi * 220.0 * (double) i / 44100.0);
    runAll ("50 ms tone", fifty.data(), fifty.size(), 44100.0);

    std::vector<float> silence (44100 * 3, 0.0f);
    runAll ("silence", silence.data(), silence.size(), 44100.0);
    HS_CHECK (hs::decodeVoice (hs::analyzeVoice ({ silence.data(), silence.size(), 44100.0 }), {}).empty());

    std::vector<float> dc (44100 * 3, 0.4f);
    runAll ("DC offset", dc.data(), dc.size(), 44100.0);
    HS_CHECK (hs::decodeVoice (hs::analyzeVoice ({ dc.data(), dc.size(), 44100.0 }), {}).empty());
    HS_CHECK (hs::decodeDrums (hs::analyzeDrums ({ dc.data(), dc.size(), 44100.0 }), {}).size() <= 1);  // at most the step at t = 0

    std::vector<float> square (44100 * 3);
    for (size_t i = 0; i < square.size(); ++i)
        square[i] = ((i / 100) % 2) ? 1.0f : -1.0f;
    runAll ("full-scale square", square.data(), square.size(), 44100.0);

    std::vector<float> nasty (44100 * 3, 0.0f);
    const auto hum = synthHum ({ { 0.3, 2.5, 60, 0.8f } }, 44100.0, 3.0);
    for (size_t i = 0; i < nasty.size(); ++i)
    {
        nasty[i] = hum[i];
        if (i % 997 == 0) nasty[i] = std::numeric_limits<float>::quiet_NaN();
        if (i % 1499 == 0) nasty[i] = std::numeric_limits<float>::infinity();
        if (i % 2003 == 0) nasty[i] = -std::numeric_limits<float>::infinity();
        if (i % 3001 == 0) nasty[i] = 1e30f;
    }
    runAll ("NaN/Inf/huge samples", nasty.data(), nasty.size(), 44100.0);

    runAll ("bad sample rate 0", silence.data(), silence.size(), 0.0);
    runAll ("bad sample rate NaN", silence.data(), silence.size(), std::numeric_limits<double>::quiet_NaN());

    // Decoders on hand-made broken analyses.
    hs::VoiceAnalysis broken;
    broken.frameRate = 86.0;
    broken.midiPitch = { 60.0f, std::numeric_limits<float>::quiet_NaN(), 61.0f };
    broken.voicedProb = { 1.0f, 1.0f };  // mismatched length
    broken.levelDb = { -10.0f, -10.0f, -10.0f };
    broken.onsetStrength = { 0.0f, 0.0f, 0.0f };
    HS_CHECK (hs::decodeVoice (broken, {}).empty());
    hs::VoiceSettings extreme;
    extreme.sensitivity = std::numeric_limits<float>::quiet_NaN();
    extreme.minNoteMs = -5.0f;
    extreme.mergeGapMs = 1e9f;
    extreme.smoothing = 7.0f;
    const auto a = hs::analyzeVoice ({ hum.data(), hum.size(), 44100.0 });
    const auto n = hs::decodeVoice (a, extreme);
    HS_CHECK (n.size() == 1);
}

HS_TEST (robust_sample_rates_8k_to_192k)
{
    const std::vector<RefNote> ref = { { 0.3, 0.8, 57, 0.8f }, { 0.9, 1.4, 60, 0.8f }, { 1.5, 2.0, 64, 0.8f }, { 2.1, 2.8, 62, 0.8f } };
    for (double sr : { 8000.0, 11025.0, 22050.0, 192000.0 })
    {
        const auto audio = synthHum (ref, sr, 3.2);
        const auto notes = hs::decodeVoice (hs::analyzeVoice ({ audio.data(), audio.size(), sr }), {});
        const auto m = matchNotes (ref, notes);
        std::printf ("    voice @ %6.0f Hz: F1 %.3f\n", sr, m.f1());
        HS_CHECK (m.f1() >= 0.99);

        std::vector<RefHit> hits = { { 0.25, DrumKind::Kick }, { 0.75, DrumKind::Snare }, { 1.25, DrumKind::Kick }, { 1.75, DrumKind::Snare } };
        const auto drums = synthDrums (hits, sr, 2.5);
        const auto all = hs::decodeDrums (hs::analyzeDrums ({ drums.data(), drums.size(), sr }), {});
        // Kick and snare notes only: the synthetic snare is white noise up to the Nyquist
        // frequency, spectrally a real snare plus a closed hat, so where the rate keeps content
        // above 5 kHz the engine may add a hat on each snare. That is reported, not failed.
        std::vector<hs::Note> dn;
        for (const auto& n : all)
            if (n.pitch == hs::drumClassToMidi (hs::DrumClass::Kick) || n.pitch == hs::drumClassToMidi (hs::DrumClass::Snare))
                dn.push_back (n);
        const auto dm = matchNotes (hitsToRefNotes (hits), dn, 0.03);
        std::printf ("    drums @ %6.0f Hz: kick/snare F1 %.3f, %zu other notes\n", sr, dm.f1(), all.size() - dn.size());
        HS_CHECK (dm.f1() >= 0.99);
        HS_CHECK (all.size() - dn.size() <= 2);
    }
}

HS_TEST (robust_cancellation_is_prompt)
{
    const double sr = 48000.0;
    std::vector<float> audio ((size_t) (300.0 * sr));
    const auto chunk = synthHum ({ { 0.2, 1.0, 60, 0.8f }, { 1.2, 2.0, 64, 0.8f } }, sr, 2.5);
    for (size_t i = 0; i < audio.size(); ++i)
        audio[i] = chunk[i % chunk.size()];
    const hs::AudioView view { audio.data(), audio.size(), sr };

    auto measure = [&] (const char* name, auto fn)
    {
        for (double delayMs : { 5.0, 300.0 })
        {
            std::atomic<bool> cancel { false };
            hs::RunContext ctx;
            ctx.cancel = &cancel;
            std::chrono::steady_clock::time_point cancelledAt;
            std::thread stopper ([&] {
                std::this_thread::sleep_for (std::chrono::duration<double, std::milli> (delayMs));
                cancelledAt = std::chrono::steady_clock::now();
                cancel = true;
            });
            fn (ctx);
            const auto done = std::chrono::steady_clock::now();
            stopper.join();
            const double latencyMs = std::chrono::duration<double, std::milli> (done - cancelledAt).count();
            std::printf ("    %-14s cancelled after %3.0f ms: returned %.1f ms later\n", name, delayMs, std::max (0.0, latencyMs));
            HS_CHECK (latencyMs < 100.0);
        }
    };
    measure ("analyzeVoice", [&] (const hs::RunContext& c) { const auto r = hs::analyzeVoice (view, c); HS_CHECK (r.numFrames() == 0); });
    measure ("analyzeDrums", [&] (const hs::RunContext& c) { const auto r = hs::analyzeDrums (view, c); HS_CHECK (r.hits.empty()); });
    measure ("estimateTempo", [&] (const hs::RunContext& c) { HS_CHECK (hs::estimateTempo (view, c) == 0.0); });
}

HS_TEST (robust_progress_is_monotonic)
{
    const auto audio = synthHum ({ { 0.2, 1.0, 60, 0.8f } }, 44100.0, 5.0);
    for (int which = 0; which < 2; ++which)
    {
        float last = -1.0f;
        bool monotonic = true;
        hs::RunContext ctx;
        ctx.progress = [&] (float p) { monotonic = monotonic && p >= last && p >= 0.0f && p <= 1.0f; last = p; };
        if (which == 0) hs::analyzeVoice ({ audio.data(), audio.size(), 44100.0 }, ctx);
        else hs::analyzeDrums ({ audio.data(), audio.size(), 44100.0 }, ctx);
        HS_CHECK (monotonic);
        HS_CHECK (last == 1.0f);
    }
}

HS_TEST (perf_five_minute_clip)
{
    const double sr = 44100.0;
    std::vector<RefNote> ref;
    for (int i = 0; i < 500; ++i)
        ref.push_back ({ 0.3 + 0.6 * i, 0.75 + 0.6 * i, 52 + (i * 5) % 19, 0.8f });
    const auto audio = synthHum (ref, sr, 300.0);
    const hs::AudioView view { audio.data(), audio.size(), sr };

    auto t0 = std::chrono::steady_clock::now();
    const auto va = hs::analyzeVoice (view);
    const double voiceSec = seconds (t0);
    t0 = std::chrono::steady_clock::now();
    const auto notes = hs::decodeVoice (va, {});
    const double decodeMs = 1000.0 * seconds (t0);
    t0 = std::chrono::steady_clock::now();
    const auto da = hs::analyzeDrums (view);
    const double drumSec = seconds (t0);
    t0 = std::chrono::steady_clock::now();
    hs::estimateTempo (view);
    const double tempoSec = seconds (t0);

    HS_METRIC ("analyzeVoice_5min_seconds", voiceSec);
    HS_METRIC ("decodeVoice_5min_ms", decodeMs);
    HS_METRIC ("analyzeDrums_5min_seconds", drumSec);
    HS_METRIC ("estimateTempo_5min_seconds", tempoSec);
    HS_METRIC ("voice_f1_5min_clip", matchNotes (ref, notes).f1());
    HS_CHECK (voiceSec < 15.0);
    HS_CHECK (matchNotes (ref, notes).f1() >= 0.95);
}
