// HumScribe engine - tiny header-only WAV reader/writer for the CLI and tests.
// (The plugin uses JUCE's audio format readers instead.)
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace hs
{

struct WavData
{
    double sampleRate = 0.0;
    int channels = 0;
    std::vector<float> mono;  // channels averaged
};

/** Parses a complete RIFF or RF64 WAVE file held in memory. */
inline bool readWavBytes (const std::vector<uint8_t>& bytes, WavData& out, std::string* error = nullptr)
{
    auto fail = [&] (const char* message) { if (error) *error = message; return false; };

    auto u16 = [&] (size_t o) { return (uint32_t) bytes[o] | ((uint32_t) bytes[o + 1] << 8); };
    auto u32 = [&] (size_t o) { return u16 (o) | (u16 (o + 2) << 16); };

    const bool isRf64 = bytes.size() >= 12 && std::memcmp (bytes.data(), "RF64", 4) == 0;
    if (bytes.size() < 44 || (! isRf64 && std::memcmp (bytes.data(), "RIFF", 4) != 0) || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
        return fail ("not a RIFF/RF64 WAVE file");

    uint32_t format = 0, channels = 0, sampleRate = 0, bits = 0;
    size_t dataOffset = 0, dataSize = 0;
    uint64_t ds64DataSize = 0;   // RF64: the real data size lives in the ds64 chunk

    for (size_t pos = 12; pos + 8 <= bytes.size();)
    {
        const uint32_t size = u32 (pos + 4);
        const size_t body = pos + 8;

        if (std::memcmp (bytes.data() + pos, "ds64", 4) == 0 && body + 16 <= bytes.size())
        {
            ds64DataSize = (uint64_t) u32 (body + 8) | ((uint64_t) u32 (body + 12) << 32);
        }
        else if (std::memcmp (bytes.data() + pos, "fmt ", 4) == 0 && body + 16 <= bytes.size())
        {
            format = u16 (body);
            channels = u16 (body + 2);
            sampleRate = u32 (body + 4);
            bits = u16 (body + 14);
            if (format == 0xfffe && size >= 26 && body + 26 <= bytes.size())
                format = u16 (body + 24);  // WAVE_FORMAT_EXTENSIBLE sub-format
        }
        else if (std::memcmp (bytes.data() + pos, "data", 4) == 0)
        {
            dataOffset = body;
            dataSize = (isRf64 && size == 0xffffffffu && ds64DataSize > 0) ? (size_t) ds64DataSize : (size_t) size;
            if (dataOffset + dataSize > bytes.size())
                dataSize = bytes.size() - dataOffset;
            break;
        }

        pos = body + size + (size & 1u);
    }

    if (dataOffset == 0 || channels == 0 || sampleRate == 0)
        return fail ("missing fmt or data chunk");

    const bool isFloat = format == 3;
    if (! isFloat && format != 1)
        return fail ("unsupported WAV encoding");

    const size_t bytesPerSample = bits / 8;
    if (bytesPerSample == 0 || bytesPerSample > 8)
        return fail ("unsupported bit depth");

    const size_t frames = dataSize / (bytesPerSample * channels);
    out.sampleRate = (double) sampleRate;
    out.channels = (int) channels;
    out.mono.assign (frames, 0.0f);

    const uint8_t* p = bytes.data() + dataOffset;
    for (size_t i = 0; i < frames; ++i)
    {
        double sum = 0.0;
        for (uint32_t c = 0; c < channels; ++c, p += bytesPerSample)
        {
            double v = 0.0;
            if (isFloat && bits == 32) { float x; std::memcpy (&x, p, 4); v = x; }
            else if (isFloat && bits == 64) { double x; std::memcpy (&x, p, 8); v = x; }
            else if (bits == 8) { v = ((int) p[0] - 128) / 128.0; }
            else if (bits == 16) { v = (int16_t) (p[0] | (p[1] << 8)) / 32768.0; }
            else if (bits == 24) { int32_t x = (p[0] << 8) | (p[1] << 16) | ((int32_t) (int8_t) p[2] << 24); v = x / 2147483648.0; }
            else if (bits == 32) { int32_t x; std::memcpy (&x, p, 4); v = x / 2147483648.0; }
            else return fail ("unsupported bit depth");
            sum += v;
        }
        out.mono[i] = (float) (sum / channels);
    }

    return true;
}

inline bool readWavFile (const std::string& path, WavData& out, std::string* error = nullptr)
{
    std::FILE* f = std::fopen (path.c_str(), "rb");
    if (f == nullptr)
    {
        if (error) *error = "cannot open file";
        return false;
    }

    std::vector<uint8_t> bytes;
    uint8_t buffer[65536];
    size_t n;
    while ((n = std::fread (buffer, 1, sizeof (buffer), f)) > 0)
        bytes.insert (bytes.end(), buffer, buffer + n);
    std::fclose (f);
    return readWavBytes (bytes, out, error);
}

/** Writes 16-bit PCM mono. */
inline bool writeWavFile (const std::string& path, const std::vector<float>& mono, double sampleRate)
{
    std::FILE* f = std::fopen (path.c_str(), "wb");
    if (f == nullptr)
        return false;

    const uint32_t dataBytes = (uint32_t) (mono.size() * 2);
    const uint32_t rate = (uint32_t) (sampleRate + 0.5);
    auto w32 = [f] (uint32_t v) { std::fwrite (&v, 4, 1, f); };
    auto w16 = [f] (uint16_t v) { std::fwrite (&v, 2, 1, f); };

    std::fwrite ("RIFF", 1, 4, f); w32 (36 + dataBytes); std::fwrite ("WAVE", 1, 4, f);
    std::fwrite ("fmt ", 1, 4, f); w32 (16); w16 (1); w16 (1); w32 (rate); w32 (rate * 2); w16 (2); w16 (16);
    std::fwrite ("data", 1, 4, f); w32 (dataBytes);

    for (float s : mono)
    {
        const float clamped = s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s);
        w16 ((uint16_t) (int16_t) (clamped * 32767.0f));
    }

    return std::fclose (f) == 0;
}

} // namespace hs
