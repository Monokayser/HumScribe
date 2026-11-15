// Parity with the Python reference (tools/python/make_reference.py, onnxruntime + numpy).
#include "AiTestSupport.h"

#include <algorithm>
#include <cmath>
#include <tuple>

using namespace hs;
using namespace hs_ai_test;

namespace
{
    // Posteriorgram tolerance. Both sides run the same ONNX graph on ORT's CPU provider, but
    // Python uses onnxruntime 1.31.1 with its default thread pool and the plugin uses 1.32.0
    // with <= 4 threads; summation order inside the convolutions/GEMMs differs, which moves
    // probabilities by ~1e-6. 1e-4 still sits two orders of magnitude below anything that
    // could change a decoded note except at an exact threshold tie.
    constexpr double kPosteriorTolerance = 1e-4;

    double maxAbsDiff (const std::vector<float>& a, const std::vector<float>& b)
    {
        double m = 0.0;
        for (size_t i = 0; i < std::min (a.size(), b.size()); ++i)
            m = std::max (m, (double) std::abs (a[i] - b[i]));
        return m;
    }

    using Key = std::tuple<double, int, double>;  // start, pitch, end

    std::vector<Key> keys (const std::vector<Note>& notes)
    {
        std::vector<Key> k;
        for (const auto& n : notes)
            k.emplace_back (n.start, n.pitch, n.end);
        std::sort (k.begin(), k.end());
        return k;
    }

    std::vector<Key> keys (const std::vector<reference::RefNoteEvent>& notes)
    {
        std::vector<Key> k;
        for (const auto& n : notes)
            k.emplace_back (n.startSeconds, n.pitch, n.endSeconds);
        std::sort (k.begin(), k.end());
        return k;
    }

    bool sameNotes (const std::vector<Key>& a, const std::vector<Key>& b, double tol)
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (std::get<1> (a[i]) != std::get<1> (b[i]) || std::abs (std::get<0> (a[i]) - std::get<0> (b[i])) > tol
                || std::abs (std::get<2> (a[i]) - std::get<2> (b[i])) > tol)
                return false;
        return true;
    }

    PolyAnalysis referenceAnalysis (const reference::File& file)
    {
        PolyAnalysis a;
        a.numFrames = file.numFrames;
        a.note = file.note;
        a.onset = file.onset;
        return a;
    }
}

HS_TEST (parity_reference_signal_is_bit_exact)
{
    const auto file = reference::load();
    HS_REQUIRE (file.ok);
    const auto signal = reference::signalInt();
    HS_CHECK (signal.size() == file.numSamples);
    HS_CHECK_MSG (reference::checksum (signal) == file.checksum, "C++ port of make_signal_int() drifted from the Python script");
}

HS_TEST (parity_decode_matches_python_notes)
{
    const auto file = reference::load();
    HS_REQUIRE (file.ok);
    HS_REQUIRE (file.sets.size() == 3);
    const PolyAnalysis analysis = referenceAnalysis (file);

    for (const auto& set : file.sets)
    {
        InstrumentSettings settings;
        settings.sensitivity = set.sensitivity;
        settings.minNoteMs = set.minNoteMs;
        const auto notes = decodePoly (analysis, settings);

        const auto mine = keys (notes);
        const auto theirs = keys (set.notes);
        std::printf ("    sensitivity %.2f, min %.1f ms: C++ %zu notes, Python %zu notes\n",
                     set.sensitivity, set.minNoteMs, mine.size(), theirs.size());
        HS_CHECK_MSG (sameNotes (mine, theirs, 1e-9), "decoded note set differs from Python");

        // Velocity is an affine map of Basic Pitch's amplitude (mean note activation).
        double worst = 0.0;
        for (const auto& ref : set.notes)
            for (const auto& n : notes)
                if (n.pitch == ref.pitch && std::abs (n.start - ref.startSeconds) < 1e-9 && std::abs (n.end - ref.endSeconds) < 1e-9)
                    worst = std::max (worst, std::abs ((double) n.velocity - std::min (1.0, 0.2 + 0.85 * ref.amplitude)));
        HS_CHECK (worst < 1e-5);
    }
}

HS_TEST (parity_analyze_matches_python_posteriorgrams)
{
    const auto file = reference::load();
    HS_REQUIRE (file.ok);
    auto& model = sharedModel();
    HS_REQUIRE (model.isLoaded());

    const auto audio = reference::signalFloat (reference::signalInt());
    const auto batchBefore = bp::runtimeTuning().batchSize;

    for (int batch : { 1, 3 })
    {
        bp::runtimeTuning().batchSize = batch;
        PolyAnalysis analysis;
        std::string error;
        const bool ok = model.analyze ({ audio.data(), audio.size(), (double) reference::kSampleRate }, analysis, error);
        HS_REQUIRE (ok);
        HS_REQUIRE (analysis.numFrames == file.numFrames);

        const double noteDiff = maxAbsDiff (analysis.note, file.note);
        const double onsetDiff = maxAbsDiff (analysis.onset, file.onset);
        std::printf ("    batch %d: frames %d, max |note - python| = %.3g, max |onset - python| = %.3g\n",
                     batch, analysis.numFrames, noteDiff, onsetDiff);
        HS_METRIC (batch == 1 ? "parity_note_max_abs_diff_batch1" : "parity_note_max_abs_diff_batch3", noteDiff);
        HS_METRIC (batch == 1 ? "parity_onset_max_abs_diff_batch1" : "parity_onset_max_abs_diff_batch3", onsetDiff);
        HS_CHECK (noteDiff <= kPosteriorTolerance);
        HS_CHECK (onsetDiff <= kPosteriorTolerance);

        // End to end: our posteriorgrams through our decoder against Python's notes.
        for (const auto& set : file.sets)
        {
            InstrumentSettings settings;
            settings.sensitivity = set.sensitivity;
            settings.minNoteMs = set.minNoteMs;
            const auto mine = keys (decodePoly (analysis, settings));
            const auto theirs = keys (set.notes);
            HS_CHECK_MSG (sameNotes (mine, theirs, 1e-9), "end-to-end notes differ at sensitivity " + std::to_string (set.sensitivity));
        }
    }
    bp::runtimeTuning().batchSize = batchBefore;
}
