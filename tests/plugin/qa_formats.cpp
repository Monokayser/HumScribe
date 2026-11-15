// Independent QA: import of unusual and corrupt files made with the installed ffmpeg, through
// the processor (loadAudioFile -> analyse -> notes), plus timing alignment of compressed formats.
//
// Files are generated at run time from one synthetic hummed melody with known notes (the
// synthetic source is only a carrier here: the question is whether every container / codec
// yields the same audio, length and notes as the WAV). If ffmpeg is not on PATH the test skips.
#include "PluginTestUtils.h"

using humscribe::SessionState;

namespace
{
juce::File qaDir()
{
    auto d = pt::outputDir().getChildFile ("qa_formats");
    d.createDirectory();
    return d;
}

bool haveFfmpeg()
{
    juce::ChildProcess cp;
    if (! cp.start ("ffmpeg -hide_banner -version"))
        return false;
    const auto out = cp.readAllProcessOutput();
    cp.waitForProcessToFinish (10000);
    return out.contains ("ffmpeg version");
}

bool ffmpeg (const juce::String& args)
{
    juce::ChildProcess cp;
    juce::StringArray cmd;
    cmd.add ("ffmpeg");
    cmd.add ("-hide_banner");
    cmd.add ("-loglevel");
    cmd.add ("error");
    cmd.add ("-y");
    cmd.addTokens (args, " ", "\"");
    for (auto& s : cmd)
        s = s.unquoted();
    if (! cp.start (cmd))
        return false;
    const auto out = cp.readAllProcessOutput();
    cp.waitForProcessToFinish (60000);
    if (cp.getExitCode() != 0)
        std::printf ("    ffmpeg failed (%s): %s\n", args.toRawUTF8(), out.toRawUTF8());
    return cp.getExitCode() == 0;
}

/** Samples of the loaded clip (mono), through the public waveform API at one bin per sample. */
std::vector<float> clipSamples (humscribe::HumScribeProcessor& p)
{
    const int n = (int) std::llround (p.getAudioLengthSeconds() * p.getAudioSampleRate());
    std::vector<float> mins, maxs;
    p.getWaveformPeaks (0.0, p.getAudioLengthSeconds(), n, mins, maxs);
    return maxs;
}

int bestLagSimple (const std::vector<float>& ref, const std::vector<float>& test, int maxLag)
{
    // test[i + lag] ~ ref[i]; positive lag = test is late.
    int best = 0;
    double bestScore = -1e300;
    const long long n = (long long) std::min (ref.size(), test.size());
    for (int lag = -maxLag; lag <= maxLag; ++lag)
    {
        double s = 0.0;
        for (long long i = maxLag; i < n - maxLag; i += 2)
            s += (double) ref[(size_t) i] * test[(size_t) (i + lag)];
        if (s > bestScore) { bestScore = s; best = lag; }
    }
    return best;
}

const std::vector<hs_test::RefNote> kMelody = {
    { 0.30, 0.80, 57 }, { 0.95, 1.40, 60 }, { 1.55, 2.10, 62 }, { 2.25, 2.70, 64 },
    { 2.85, 3.50, 67 }, { 3.65, 4.10, 64 }, { 4.25, 4.80, 62 }, { 4.95, 5.70, 60 },
};

struct Outcome
{
    bool loaded = false;
    juce::String message;
    double seconds = 0.0, rate = 0.0;
    double f1 = -1.0, meanSignedOnsetMs = 0.0;
};

Outcome importAndAnalyse (humscribe::HumScribeProcessor& p, const juce::File& f)
{
    Outcome o;
    const auto r = p.loadAudioFile (f);
    o.loaded = r.wasOk();
    o.message = r.getErrorMessage();
    if (! o.loaded)
        return o;

    o.seconds = p.getAudioLengthSeconds();
    o.rate = p.getAudioSampleRate();
    if (! p.startAnalysis())
        return o;
    if (! pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000))
        return o;

    const auto& notes = p.getDocument().getNotes();
    o.f1 = hs_test::matchNotes (kMelody, notes).f1();

    // Signed onset offset of matched notes (+ = late), with a wide window to see shifts.
    double sum = 0.0;
    int count = 0;
    for (const auto& ref : kMelody)
        for (const auto& n : notes)
            if (n.pitch == ref.pitch && std::abs (n.start - ref.start) < 0.1)
            {
                sum += n.start - ref.start;
                ++count;
                break;
            }
    o.meanSignedOnsetMs = count > 0 ? 1000.0 * sum / count : 0.0;
    return o;
}
} // namespace

HS_TEST (qa_import_ffmpeg_formats_and_alignment)
{
    if (! haveFfmpeg())
    {
        std::printf ("    SKIP: ffmpeg not on PATH\n");
        return;
    }

    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Voice);

    const auto dir = qaDir();
    const auto source = dir.getChildFile ("source_44k_mono16.wav");
    HS_REQUIRE (pt::writeWav (source, { hs_test::synthHum (kMelody, 44100.0, 6.0) }, 44100.0, 16));
    const auto src = source.getFullPathName().quoted();

    struct Variant { const char* file; const char* args; bool compressed; };
    const Variant variants[] = {
        { "u8_22k_mono.wav",       "-ar 22050 -c:a pcm_u8",                                              false },
        { "s24_48k_5p1.wav",       "-ar 48000 -af pan=5.1|c0=c0|c1=c0|c2=c0|c3=c0|c4=c0|c5=c0 -c:a pcm_s24le", false },
        { "s16_8k_mono.wav",       "-ar 8000 -c:a pcm_s16le",                                            false },
        { "f32_192k_stereo.wav",   "-ar 192000 -ac 2 -c:a pcm_f32le",                                    false },
        { "s32_96k_mono.wav",      "-ar 96000 -c:a pcm_s32le",                                           false },
        { "rf64_48k.wav",          "-ar 48000 -c:a pcm_s16le -rf64 always",                              false },
        { "s16be_44k.aiff",        "-c:a pcm_s16be",                                                     false },
        { "flac24_48k_stereo.flac","-ar 48000 -ac 2 -c:a flac -sample_fmt s32",                          false },
        { "mp3_192k_44k.mp3",      "-c:a libmp3lame -b:a 192k",                                          true },
        { "mp3_vbr_48k_stereo.mp3","-ar 48000 -ac 2 -c:a libmp3lame -q:a 4",                             true },
        { "mp3_32k_mono_8k.mp3",   "-ar 8000 -c:a libmp3lame -b:a 32k",                                  true },
        { "vorbis_44k.ogg",        "-c:a libvorbis -q:a 5",                                              true },
    };

    // Reference: the WAV itself.
    const auto refOutcome = importAndAnalyse (p, source);
    HS_REQUIRE (refOutcome.loaded);
    const auto refSamples = clipSamples (p);
    std::printf ("    %-26s loaded=%d len=%.4f s rate=%6.0f F1=%.3f onset%+.1f ms\n", "source WAV (reference)", (int) refOutcome.loaded,
                 refOutcome.seconds, refOutcome.rate, refOutcome.f1, refOutcome.meanSignedOnsetMs);

    for (const auto& v : variants)
    {
        const auto out = dir.getChildFile (v.file);
        if (! ffmpeg ("-i " + src + " " + juce::String (v.args) + " " + out.getFullPathName().quoted()))
        {
            std::printf ("    %-26s could not be generated (ffmpeg encoder missing?)\n", v.file);
            continue;
        }

        const auto o = importAndAnalyse (p, out);
        juce::String lagText;
        if (o.loaded && std::abs (o.rate - 44100.0) < 1.0)
        {
            const int lag = bestLagSimple (refSamples, clipSamples (p), 4000);
            lagText = " lag " + juce::String (lag) + " smp (" + juce::String (1000.0 * lag / 44100.0, 1) + " ms)";
        }
        std::printf ("    %-26s loaded=%d len=%.4f s rate=%6.0f F1=%.3f onset%+.1f ms%s %s\n", v.file, (int) o.loaded, o.seconds, o.rate,
                     o.f1, o.meanSignedOnsetMs, lagText.toRawUTF8(), o.loaded ? "" : o.message.toRawUTF8());

        HS_CHECK_MSG (o.loaded, std::string (v.file) + ": " + o.message.toStdString());
        if (! o.loaded)
            continue;

        // Length: PCM must be exact (to one sample at the file rate); lossy codecs may pad a frame.
        const double lengthTolerance = v.compressed ? 0.06 : 1.5 / o.rate;
        HS_CHECK_MSG (std::abs (o.seconds - 6.0) <= lengthTolerance,
                      std::string (v.file) + " length " + std::to_string (o.seconds) + " s, expected 6.0");
        HS_CHECK_MSG (o.f1 >= refOutcome.f1 - 0.15, std::string (v.file) + " F1 " + std::to_string (o.f1) + " vs WAV " + std::to_string (refOutcome.f1));
        // Notes from a compressed copy should not be shifted against the WAV by more than ~10 ms.
        HS_CHECK_MSG (std::abs (o.meanSignedOnsetMs - refOutcome.meanSignedOnsetMs) <= 10.0,
                      std::string (v.file) + " onsets shifted by " + std::to_string (o.meanSignedOnsetMs - refOutcome.meanSignedOnsetMs) + " ms vs WAV");
    }
}

HS_TEST (qa_import_corrupt_and_odd_files_fail_cleanly)
{
    if (! haveFfmpeg())
    {
        std::printf ("    SKIP: ffmpeg not on PATH\n");
        return;
    }

    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;
    const auto dir = qaDir();
    const auto source = dir.getChildFile ("source_44k_mono16.wav");
    HS_REQUIRE (pt::writeWav (source, { hs_test::synthHum (kMelody, 44100.0, 6.0) }, 44100.0, 16));
    const auto src = source.getFullPathName().quoted();

    const auto mp3 = dir.getChildFile ("whole.mp3");
    const auto flac = dir.getChildFile ("whole.flac");
    const auto opus = dir.getChildFile ("opus_in_ogg.ogg");
    HS_REQUIRE (ffmpeg ("-i " + src + " -c:a libmp3lame -b:a 128k " + mp3.getFullPathName().quoted()));
    HS_REQUIRE (ffmpeg ("-i " + src + " -c:a flac " + flac.getFullPathName().quoted()));
    const bool haveOpus = ffmpeg ("-i " + src + " -ar 48000 -c:a libopus " + opus.getFullPathName().quoted());

    auto truncatedCopy = [&] (const juce::File& from, const char* name, double fraction)
    {
        juce::MemoryBlock mb;
        from.loadFileAsData (mb);
        const auto f = dir.getChildFile (name);
        f.replaceWithData (mb.getData(), (size_t) (mb.getSize() * fraction));
        return f;
    };

    auto corruptedCopy = [&] (const juce::File& from, const char* name, size_t offset)
    {
        juce::MemoryBlock mb;
        from.loadFileAsData (mb);
        juce::Random r (7);
        auto* d = (uint8_t*) mb.getData();
        for (size_t i = offset; i < mb.getSize(); i += 3)
            d[i] = (uint8_t) r.nextInt (256);
        const auto f = dir.getChildFile (name);
        f.replaceWithData (mb.getData(), mb.getSize());
        return f;
    };

    struct Case { juce::File file; const char* what; };
    std::vector<Case> cases = {
        { truncatedCopy (source, "truncated_wav_40pct.wav", 0.4), "WAV whose data chunk is cut at 40%" },
        { truncatedCopy (source, "header_only.wav", 0.0) , "0-byte .wav" },
        { truncatedCopy (mp3, "truncated_mp3_50pct.mp3", 0.5), "MP3 cut at 50%" },
        { truncatedCopy (flac, "truncated_flac_50pct.flac", 0.5), "FLAC cut at 50%" },
        { corruptedCopy (mp3, "garbled_mp3.mp3", 2000), "MP3 with every 3rd byte randomised after 2 kB" },
        { corruptedCopy (flac, "garbled_flac.flac", 4000), "FLAC with every 3rd byte randomised after 4 kB" },
        { corruptedCopy (source, "garbled_wav_header.wav", 20), "WAV with a randomised fmt chunk" },
        { truncatedCopy (mp3, "zero_length.mp3", 0.0), "0-byte .mp3" },
    };

    // MP3 data with a .wav name.
    {
        const auto f = dir.getChildFile ("mp3_named_as.wav");
        mp3.copyFileTo (f);
        cases.push_back ({ f, "MP3 bytes in a file named .wav" });
    }
    if (haveOpus)
        cases.push_back ({ opus, "Opus in an .ogg container (JUCE decodes Vorbis only)" });

    // A directory named like an audio file.
    {
        const auto d = dir.getChildFile ("a_folder.wav");
        d.createDirectory();
        cases.push_back ({ d, "a folder named .wav" });
    }

    // Non-ASCII path (Cyrillic folder, CJK file name) for the compressed readers, which use
    // their own stream code paths.
    {
        const auto folder = dir.getChildFile (juce::String (juce::CharPointer_UTF8 ("\xd0\x9f\xd0\xb5\xd1\x81\xd0\xbd\xd1\x8f")));
        folder.createDirectory();
        const auto mp3u = folder.getChildFile (juce::String (juce::CharPointer_UTF8 ("\xe6\xad\x8c ")) + "song.mp3");
        const auto flacu = folder.getChildFile (juce::String (juce::CharPointer_UTF8 ("\xe6\xad\x8c ")) + "song.flac");
        mp3.copyFileTo (mp3u);
        flac.copyFileTo (flacu);
        cases.push_back ({ mp3u, "MP3 at a non-ASCII path" });
        cases.push_back ({ flacu, "FLAC at a non-ASCII path" });
    }

    for (const auto& c : cases)
    {
        // Start every case from a known good session so "keeps the session on failure" is checked.
        HS_REQUIRE (p.loadAudioFile (source).wasOk());
        const auto before = p.getAudioSourceName();

        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto r = p.loadAudioFile (c.file);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        const auto state = p.getSessionState();
        std::printf ("    %-50s -> %s in %.0f ms; len %.3f s; %s\n", c.what, r.wasOk() ? "LOADED" : "rejected", ms,
                     p.getAudioLengthSeconds(), r.wasOk() ? p.getStatusMessage().text.toRawUTF8() : r.getErrorMessage().toRawUTF8());

        HS_CHECK (ms < 10000.0);
        if (r.failed())
        {
            HS_CHECK (state == SessionState::HasAudio);
            HS_CHECK (p.getAudioSourceName() == before);
            HS_CHECK (p.getStatusMessage().isError);
            HS_CHECK (r.getErrorMessage().isNotEmpty());
        }
        else
        {
            HS_CHECK (state == SessionState::HasAudio);
            HS_CHECK (p.getAudioLengthSeconds() > 0.0 && p.getAudioLengthSeconds() <= 6.5);
            // Whatever was decoded must analyse without failing.
            HS_CHECK (p.startAnalysis() || p.getStatusMessage().isError);
            HS_CHECK (pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000));
        }
    }
}
