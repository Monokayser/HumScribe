// Independent QA, pass 2: import cases left open by the QA-007 fix.
//
// Pass 1's "0-byte" cases were made with juce::File::replaceWithData (..., 0), which DELETES the
// file, so they really tested a missing file. Here a genuinely empty file is created. A WAV cut
// short by a recorder crash (header claims more data than the file holds) should load the audio
// that is there, as the QA-007 fix claims for truncated files.
#include "PluginTestUtils.h"

using namespace humscribe;

namespace
{
juce::File dir2()
{
    auto d = pt::outputDir().getChildFile ("qa_import2");
    d.createDirectory();
    return d;
}

juce::File makeEmpty (const char* name)
{
    auto f = dir2().getChildFile (name);
    f.deleteFile();
    { juce::FileOutputStream out (f); }   // opened and closed: exists with 0 bytes
    return f;
}
} // namespace

HS_TEST (qa_import_real_zero_byte_files_say_empty)
{
    pt::initJuce();
    HumScribeProcessor p;
    for (const char* name : { "empty.wav", "empty.mp3", "empty.flac" })
    {
        const auto f = makeEmpty (name);
        HS_REQUIRE (f.existsAsFile() && f.getSize() == 0);
        const auto r = p.loadAudioFile (f);
        std::printf ("    %-11s -> %s \"%s\"\n", name, r.wasOk() ? "LOADED" : "rejected", r.getErrorMessage().toRawUTF8());
        HS_CHECK (! r.wasOk());
        HS_CHECK_MSG (r.getErrorMessage().contains ("empty"), std::string (name) + ": message does not say the file is empty");
    }
}

HS_TEST (qa_import_truncated_wav_keeps_the_audio_that_is_there)
{
    pt::initJuce();
    const auto src = dir2().getChildFile ("full_6s.wav");
    HS_REQUIRE (pt::writeWav (src, { hs_test::synthHum ({ { 0.3, 1.0, 60 }, { 1.5, 2.5, 64 }, { 3.0, 4.0, 67 }, { 4.5, 5.5, 72 } }, 44100.0, 6.0) }, 44100.0, 16));
    juce::MemoryBlock mb;
    HS_REQUIRE (src.loadFileAsData (mb));

    HumScribeProcessor p;
    int loaded = 0;
    for (double fraction : { 0.4, 0.7, 0.95 })
    {
        const auto f = dir2().getChildFile ("cut_" + juce::String (juce::roundToInt (fraction * 100)) + ".wav");
        HS_REQUIRE (f.replaceWithData (mb.getData(), (size_t) (mb.getSize() * fraction)));
        const auto r = p.loadAudioFile (f);
        const double expected = 6.0 * fraction;   // header (44 bytes) is negligible
        std::printf ("    WAV cut at %3.0f%% -> %s, %.2f s (about %.2f s present) \"%s\"\n", fraction * 100.0,
                     r.wasOk() ? "LOADED" : "rejected", r.wasOk() ? p.getAudioLengthSeconds() : 0.0, expected,
                     (r.wasOk() ? p.getStatusMessage().text : r.getErrorMessage()).toRawUTF8());
        if (r.wasOk() && std::abs (p.getAudioLengthSeconds() - expected) < 0.1)
            ++loaded;
    }
    HS_CHECK_MSG (loaded == 3, "truncated WAV files are rejected instead of loading the audio present");
}
