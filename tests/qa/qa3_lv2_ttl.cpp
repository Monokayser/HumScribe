// Independent QA pass 3: static review of the generated LV2 bundle (pluginval cannot load a build
// LV2 on a machine with HumScribe installed system-wide, see docs/history/briefs/qa3.md). Reads the TTL
// files next to the Release build; skips when the plugin was not built.
#include "hs_test.h"

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace fs = std::filesystem;

namespace
{
fs::path bundle()
{
    // HS_TEST_OUTPUT_DIR = <build>/tests/output
    return fs::path (HS_TEST_OUTPUT_DIR).parent_path().parent_path() / "plugin" / "HumScribe_artefacts" / "Release" / "LV2"
           / "HumScribe.lv2";
}

std::string readText (const fs::path& p)
{
    std::ifstream f (p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int count (const std::string& text, const std::string& what)
{
    int n = 0;
    for (size_t pos = text.find (what); pos != std::string::npos; pos = text.find (what, pos + 1))
        ++n;
    return n;
}
} // namespace

HS_TEST (qa3_lv2_bundle_ttl_review)
{
    const auto dir = bundle();
    if (! fs::exists (dir / "manifest.ttl"))
    {
        std::printf ("    SKIP: %s not built\n", dir.string().c_str());
        return;
    }
    const auto manifest = readText (dir / "manifest.ttl");
    const auto dsp = readText (dir / "dsp.ttl");
    const auto ui = readText (dir / "ui.ttl");

    HS_CHECK (manifest.find ("<urn:humscribe:plugin:humscribe>") != std::string::npos);
    HS_CHECK (manifest.find ("lv2:binary <HumScribe.dll>") != std::string::npos);
    HS_CHECK (fs::exists (dir / "HumScribe.dll") && fs::exists (dir / "onnxruntime.dll"));
    HS_CHECK (ui.find ("ui:WindowsUI") != std::string::npos || manifest.find ("ui:WindowsUI") != std::string::npos);

    // Every parameter of the new feature round is exposed and writable.
    for (const char* id : { "plug:instrument", "plug:autoScale", "plug:playAudio", "plug:playNotes" })
        HS_CHECK_MSG (count (dsp, id) >= 3, std::string (id) + " declared, readable and writable");
    HS_CHECK (dsp.find ("\"Acoustic Piano\"") != std::string::npos && dsp.find ("\"Harmonium\"") != std::string::npos);

    const int audioIn = count (dsp, "lv2:InputPort , lv2:AudioPort");
    const int audioOut = count (dsp, "lv2:OutputPort , lv2:AudioPort");
    const bool midiOut = dsp.find ("midi:MidiEvent") != std::string::npos;
    std::printf ("    LV2 ports: %d audio in, %d audio out, MIDI out %s, latency port %s\n", audioIn, audioOut,
                 midiOut ? "yes" : "no", dsp.find ("lv2:reportsLatency") != std::string::npos ? "yes" : "no");
    std::printf ("    (LV2 port lists are fixed: the mono/stereo pairings exist only in VST3 and the app)\n");
    HS_CHECK (audioIn == 2 && audioOut == 2 && midiOut);

    // Presets: JUCE writes one per program. An empty label shows as a nameless preset in hosts.
    const std::regex label ("pset:Preset[^.]*rdfs:label \"([^\"]*)\"");
    std::smatch m;
    if (std::regex_search (manifest, m, label))
    {
        std::printf ("    preset label: \"%s\"\n", m[1].str().c_str());
        HS_CHECK_MSG (! m[1].str().empty(), "QA-208: the LV2 bundle declares a preset with an empty name");
    }
}
