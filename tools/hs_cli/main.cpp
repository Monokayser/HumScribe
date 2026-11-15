// hs_cli - command line front end for the HumScribe engine.
// Used for integration tests, benchmarking and batch conversion.
//
//   hs_cli input.wav output.mid [--mode voice|drums|instrument] [--sensitivity 0..1]
//          [--min-note-ms N] [--bpm N] [--quantize 4|8|16|32] [--mono]
//          [--ort path] [--model path] [--quiet]
#include "hs/Engine.h"
#include "hs/MidiFile.h"
#include "hs/NoteOps.h"
#include "hs/WavIO.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static bool readFile (const std::string& path, std::vector<uint8_t>& out)
{
    std::FILE* f = std::fopen (path.c_str(), "rb");
    if (f == nullptr)
        return false;
    uint8_t buffer[65536];
    size_t n;
    while ((n = std::fread (buffer, 1, sizeof (buffer), f)) > 0)
        out.insert (out.end(), buffer, buffer + n);
    std::fclose (f);
    return true;
}

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::printf ("usage: hs_cli input.wav output.mid [--mode voice|drums|instrument] [--sensitivity 0..1]\n"
                     "              [--min-note-ms N] [--bpm N] [--quantize 4|8|16|32] [--mono]\n"
                     "              [--ort path] [--model path] [--quiet]\n");
        return 2;
    }

    const std::string inputPath = argv[1], outputPath = argv[2];
    hs::Mode mode = hs::Mode::Voice;
    hs::Settings settings;
    std::string ortPath = HS_DEFAULT_ORT_LIBRARY, modelPath = HS_DEFAULT_MODEL_FILE;
    double bpmOverride = 0.0;
    int quantizeDivision = 0;
    bool quiet = false;

    for (int i = 3; i < argc; ++i)
    {
        const std::string arg = argv[i];
        auto next = [&] () -> const char* { return i + 1 < argc ? argv[++i] : ""; };

        if (arg == "--mode")
        {
            const std::string m = next();
            if (m == "voice") mode = hs::Mode::Voice;
            else if (m == "drums") mode = hs::Mode::Drums;
            else if (m == "instrument") mode = hs::Mode::Instrument;
            else { std::fprintf (stderr, "unknown mode '%s'\n", m.c_str()); return 2; }
        }
        else if (arg == "--sensitivity")
        {
            const float s = (float) std::atof (next());
            settings.voice.sensitivity = settings.drums.sensitivity = settings.instrument.sensitivity = s;
        }
        else if (arg == "--min-note-ms")
        {
            const float ms = (float) std::atof (next());
            settings.voice.minNoteMs = settings.instrument.minNoteMs = ms;
        }
        else if (arg == "--bpm")      bpmOverride = std::atof (next());
        else if (arg == "--quantize") quantizeDivision = std::atoi (next());
        else if (arg == "--mono")     settings.instrument.monophonic = true;
        else if (arg == "--ort")      ortPath = next();
        else if (arg == "--model")    modelPath = next();
        else if (arg == "--quiet")    quiet = true;
        else { std::fprintf (stderr, "unknown option '%s'\n", arg.c_str()); return 2; }
    }

    hs::WavData wav;
    std::string error;
    if (! hs::readWavFile (inputPath, wav, &error))
    {
        std::fprintf (stderr, "could not read '%s': %s\n", inputPath.c_str(), error.c_str());
        return 1;
    }

    hs::Engine engine;
    std::vector<uint8_t> model;
    if (mode == hs::Mode::Instrument)
    {
        if (! readFile (modelPath, model))
        {
            std::fprintf (stderr, "could not read model '%s'\n", modelPath.c_str());
            return 1;
        }
        engine.configureAi (ortPath, model.data(), model.size());
    }

    const hs::AudioView audio { wav.mono.data(), wav.mono.size(), wav.sampleRate };
    const auto t0 = std::chrono::steady_clock::now();
    const auto analysis = engine.analyze (audio, mode);
    const double analysisMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();

    if (! analysis.ok)
    {
        std::fprintf (stderr, "analysis failed: %s\n", analysis.error.c_str());
        return 1;
    }

    const auto t1 = std::chrono::steady_clock::now();
    auto notes = hs::Engine::decode (analysis, settings);
    const double decodeMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t1).count();

    double bpm = bpmOverride > 0.0 ? bpmOverride : analysis.bpm;
    if (bpm <= 0.0)
        bpm = hs::estimateTempoFromNotes (notes);
    if (bpm <= 0.0)
        bpm = 120.0;

    if (quantizeDivision > 0)
    {
        hs::QuantizeOptions q;
        q.bpm = bpm;
        q.division = quantizeDivision;
        hs::quantize (notes, q);
    }

    hs::MidiWriteOptions options;
    options.bpm = bpm;
    options.channel = mode == hs::Mode::Drums ? 9 : 0;
    if (! hs::writeMidiFile (outputPath, notes, options))
    {
        std::fprintf (stderr, "could not write '%s'\n", outputPath.c_str());
        return 1;
    }

    if (! quiet)
    {
        for (const auto& n : notes)
            std::printf ("%8.3f %8.3f  %3d  vel %.2f  conf %.2f\n", n.start, n.end, n.pitch, n.velocity, n.confidence);
    }

    std::printf ("audio %.2f s @ %.0f Hz | %zu notes | tempo %.1f BPM | analysis %.0f ms (%.1fx real time) | decode %.2f ms\n",
                 analysis.duration, wav.sampleRate, notes.size(), bpm, analysisMs,
                 analysisMs > 0.0 ? analysis.duration * 1000.0 / analysisMs : 0.0, decodeMs);
    return 0;
}
