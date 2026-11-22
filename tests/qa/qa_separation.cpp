// Layer separation (Spleeter 5 stems) on real recordings.
//
// Material: tools/python/separation_reference.py builds a 17 s stereo mix of a real singer (Choral
// Singing Dataset), a real drum kit (IDMT-SMT-Drums) and a real piano (MAESTRO) under
// HS_QA_DATA/generated/separation, plus Spleeter's own output computed with TensorFlow's stft /
// inverse_stft and the same ONNX masks.
//
// 1. HumScribe's C++ STFT path reproduces that reference.
// 2. Separation quality: SDR of each stem against the true source, compared with doing nothing
//    (using the mix itself as the estimate).
// 3. Speed.
#include "hs_test.h"

#include "hs/Separation.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;

namespace
{
struct Stereo
{
    std::vector<float> l, r;
    size_t size() const { return l.size(); }
};

/** Minimal reader for the float32 WAV files the Python script writes. */
bool readFloatWav (const fs::path& p, Stereo& out)
{
    std::ifstream f (p, std::ios::binary);
    std::vector<char> b ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    if (b.size() < 44 || std::memcmp (b.data(), "RIFF", 4) != 0)
        return false;
    auto u32 = [&] (size_t o) { uint32_t v; std::memcpy (&v, &b[o], 4); return v; };
    auto u16 = [&] (size_t o) { uint16_t v; std::memcpy (&v, &b[o], 2); return v; };
    size_t pos = 12;
    int channels = 0, bits = 0, format = 0;
    while (pos + 8 <= b.size())
    {
        const uint32_t size = u32 (pos + 4);
        if (std::memcmp (&b[pos], "fmt ", 4) == 0)
        {
            format = u16 (pos + 8);
            channels = u16 (pos + 10);
            bits = u16 (pos + 22);
            if (format == 0xfffe)
                format = u16 (pos + 32);
        }
        else if (std::memcmp (&b[pos], "data", 4) == 0)
        {
            if (format != 3 || bits != 32 || channels < 1)
                return false;
            const size_t frames = std::min ((size_t) size, b.size() - pos - 8) / (4 * (size_t) channels);
            out.l.resize (frames);
            out.r.resize (frames);
            const char* d = &b[pos + 8];
            for (size_t i = 0; i < frames; ++i)
            {
                std::memcpy (&out.l[i], d + (i * channels) * 4, 4);
                std::memcpy (&out.r[i], d + (i * channels + (channels > 1 ? 1 : 0)) * 4, 4);
            }
            return true;
        }
        pos += 8 + size + (size & 1);
    }
    return false;
}

double sdr (const Stereo& truth, const Stereo& est)
{
    double s = 0.0, e = 0.0;
    const size_t n = std::min (truth.size(), est.size());
    for (size_t i = 0; i < n; ++i)
    {
        s += (double) truth.l[i] * truth.l[i] + (double) truth.r[i] * truth.r[i];
        const double dl = truth.l[i] - est.l[i], dr = truth.r[i] - est.r[i];
        e += dl * dl + dr * dr;
    }
    return 10.0 * std::log10 ((s + 1e-12) / (e + 1e-12));
}

fs::path separationDir()
{
    if (const char* env = std::getenv ("HS_QA_DATA"))
        return fs::path (env) / "generated" / "separation";
    return fs::path (__FILE__).parent_path().parent_path().parent_path() / "qa_data" / "generated" / "separation";
}

const char* kFileStem[hs::kNumStems] = { "vocals", "piano", "drums", "bass", "other" };
} // namespace

HS_TEST (qa_separation_real_mix_matches_reference_and_separates)
{
    const auto dir = separationDir();
    if (! fs::exists (dir / "mix.wav") || ! fs::exists (HS_TEST_SEPARATION_MODEL))
    {
        std::printf ("    SKIP: %s or the separation model not found (run tools/python/separation_reference.py)\n",
                     dir.string().c_str());
        return;
    }

    Stereo mix;
    HS_REQUIRE (readFloatWav (dir / "mix.wav", mix));

    hs::StemSeparator sep;
    std::string error;
    HS_REQUIRE_MSG (sep.load (HS_TEST_ORT_LIBRARY, HS_TEST_SEPARATION_MODEL, error), error);

    std::map<int, Stereo> stems;
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = sep.separate ({ mix.l.data(), mix.r.data(), mix.size(), 44100.0 },
                                  [&] (hs::Stem s, const float* l, const float* r, size_t n)
                                  {
                                      auto& st = stems[(int) s];
                                      st.l.insert (st.l.end(), l, l + n);
                                      st.r.insert (st.r.end(), r, r + n);
                                      return true;
                                  },
                                  error);
    const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    HS_REQUIRE_MSG (ok, error);
    const double audioSeconds = (double) mix.size() / 44100.0;
    std::printf ("    separated %.1f s of audio in %.2f s (%.2fx real time)\n", audioSeconds, seconds, seconds / audioSeconds);
    HS_METRIC ("separation_rtf", seconds / audioSeconds);

    // 1. Same output as Spleeter's TensorFlow STFT path.
    for (int s = 0; s < hs::kNumStems; ++s)
    {
        HS_CHECK (stems[s].size() == mix.size());
        Stereo ref;
        HS_REQUIRE (readFloatWav (dir / (std::string ("ref_") + kFileStem[s] + ".wav"), ref));
        const double match = sdr (ref, stems[s]);
        std::printf ("    %-6s vs TensorFlow reference: %.1f dB\n", kFileStem[s], match);
        HS_CHECK_MSG (match > 40.0, std::string (kFileStem[s]) + " differs from Spleeter's reference");
    }

    // 2. Quality against the true sources.
    for (const auto& [name, index, minGain] : { std::tuple { "vocals", 0, 6.0 }, std::tuple { "drums", 2, 6.0 },
                                                std::tuple { "piano", 1, 0.0 } })
    {
        Stereo truth;
        HS_REQUIRE (readFloatWav (dir / (std::string ("true_") + name + ".wav"), truth));
        const double baseline = sdr (truth, mix);
        const double got = sdr (truth, stems[index]);
        std::printf ("    %-6s SDR %.1f dB (the unseparated mix: %.1f dB, gain %+.1f dB)\n", name, got, baseline, got - baseline);
        HS_METRIC ((std::string ("separation_sdr_") + name).c_str(), got);
        HS_CHECK_MSG (got - baseline > minGain, std::string (name) + " separation gain too small");
    }
}
