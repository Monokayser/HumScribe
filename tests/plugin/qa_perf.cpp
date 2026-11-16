// Independent QA, pass 2: cost of a full workflow on a 5-minute clip through the real processor
// (JUCE import path, not the CLI), in every mode: import, analyse, 20 knob moves (re-detect),
// export. Reports wall time, process CPU time and peak working set / private bytes. Then 30
// analyse + re-detect cycles on the same clip to look for growth. Metrics only, plus loose
// sanity limits fixed before running (analysis faster than real time, no growth > 50 MB).
#include "PluginTestUtils.h"

#include <windows.h>
#include <psapi.h>

using namespace humscribe;

namespace
{
struct Usage { double cpuS = 0.0, privateMB = 0.0, peakWorkingMB = 0.0; };

Usage usage()
{
    Usage u;
    FILETIME c, e, k, us;
    GetProcessTimes (GetCurrentProcess(), &c, &e, &k, &us);
    auto secs = [] (FILETIME f) { return (double) ((((unsigned long long) f.dwHighDateTime) << 32) | f.dwLowDateTime) * 1e-7; };
    u.cpuS = secs (k) + secs (us);
    PROCESS_MEMORY_COUNTERS_EX pmc {};
    K32GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &pmc, sizeof (pmc));
    u.privateMB = (double) pmc.PrivateUsage / (1024.0 * 1024.0);
    u.peakWorkingMB = (double) pmc.PeakWorkingSetSize / (1024.0 * 1024.0);
    return u;
}

double now() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

bool analyse (HumScribeProcessor& p)
{
    if (! p.startAnalysis())
        return false;
    return pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 300000) && p.getSessionState() == SessionState::HasNotes;
}
} // namespace

HS_TEST (qa_perf_5min_workflow_all_modes)
{
    pt::initJuce();
    // 5 minutes, 48 kHz stereo 24-bit: a hummed melody over a drum loop (both engines get work).
    const double sr = 48000.0, seconds = 300.0;
    std::vector<hs_test::RefNote> melody;
    for (int i = 0; i < 600; ++i)
        melody.push_back ({ 0.25 + i * 0.5, 0.25 + i * 0.5 + 0.4, 55 + (i * 7) % 17, 0.8f });
    auto hum = hs_test::synthHum (melody, sr, seconds);
    std::vector<hs_test::RefHit> hits;
    for (int i = 0; i < (int) (seconds * 4) - 4; ++i)
        hits.push_back ({ 0.1 + i * 0.25, i % 4 == 0 ? hs_test::DrumKind::Kick : (i % 4 == 2 ? hs_test::DrumKind::Snare : hs_test::DrumKind::ClosedHat), 0.7f });
    const auto drums = hs_test::synthDrums (hits, sr, seconds);
    std::vector<float> l (hum.size()), r (hum.size());
    for (size_t i = 0; i < hum.size(); ++i) { l[i] = 0.6f * hum[i] + 0.3f * drums[i]; r[i] = 0.5f * hum[i] + 0.4f * drums[i]; }
    const auto file = pt::outputDir().getChildFile ("qa_perf_5min.wav");
    HS_REQUIRE (pt::writeWav (file, { l, r }, sr, 24));
    { std::vector<float>().swap (hum); }

    HumScribeProcessor p;
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    const auto base = usage();
    std::printf ("    baseline: private %.1f MB, peak working set %.1f MB\n", base.privateMB, base.peakWorkingMB);
    std::printf ("    mode        import s  analyse s (CPU s)  20 knob moves s  export ms   notes  private MB  peak WS MB\n");

    for (auto mode : { InputMode::Voice, InputMode::Drums, InputMode::Instrument })
    {
        p.setInputMode (mode);
        double t = now();
        HS_REQUIRE (p.loadAudioFile (file).wasOk());
        const double importS = now() - t;
        auto u0 = usage();
        t = now();
        HS_CHECK (analyse (p));
        const double analyseS = now() - t;
        const double analyseCpu = usage().cpuS - u0.cpuS;
        t = now();
        for (int k = 0; k < 20; ++k)
        {
            pt::setParam (p, ParamID::sensitivity, (float) (k % 2 == 0 ? 0.3 + 0.02 * k : 0.7 - 0.02 * k));
            pt::pump (0);
            p.redetectNotes();
        }
        pt::pump (50);
        const double knobS = now() - t;
        t = now();
        HS_CHECK (p.exportMidi (pt::outputDir().getChildFile ("qa_perf.mid")).wasOk());
        const double exportMs = (now() - t) * 1000.0;
        const auto u = usage();
        const char* names[] = { "Voice", "Drums", "Instrument", "Import" };
        std::printf ("    %-11s %7.2f   %7.2f (%6.2f)      %7.2f          %6.1f   %6zu   %8.1f   %8.1f\n", names[(int) mode], importS,
                     analyseS, analyseCpu, knobS, exportMs, p.getDocument().getNotes().size(), u.privateMB, u.peakWorkingMB);
        HS_METRIC ((std::string ("qa_perf_5min_analyse_s_") + names[(int) mode]).c_str(), analyseS);
        HS_CHECK (analyseS < seconds);
    }

    // Leak check: 30 analyse + re-detect cycles (10 per mode) on the 5-minute clip.
    const auto before = usage();
    for (int c = 0; c < 30; ++c)
    {
        p.setInputMode ((InputMode) (c % 3));
        HS_REQUIRE (p.loadAudioFile (file).wasOk());
        HS_CHECK (analyse (p));
        pt::setParam (p, ParamID::sensitivity, c % 2 == 0 ? 0.4f : 0.6f);
        p.redetectNotes();
        pt::pump (10);
    }
    const auto after = usage();
    std::printf ("    30 more cycles: private %.1f -> %.1f MB (%+.1f MB), peak working set %.1f MB\n", before.privateMB, after.privateMB,
                 after.privateMB - before.privateMB, after.peakWorkingMB);
    HS_METRIC ("qa_perf_5min_private_growth_30_cycles_mb", after.privateMB - before.privateMB);
    HS_CHECK (after.privateMB - before.privateMB < 50.0);
    p.releaseResources();
}
