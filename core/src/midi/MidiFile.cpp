#include "hs/MidiFile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#ifdef _WIN32
 #include <windows.h>
#endif

namespace hs
{
namespace
{
    void put32 (std::vector<uint8_t>& b, uint32_t v)
    {
        b.push_back ((uint8_t) (v >> 24)); b.push_back ((uint8_t) (v >> 16));
        b.push_back ((uint8_t) (v >> 8));  b.push_back ((uint8_t) v);
    }

    void put16 (std::vector<uint8_t>& b, uint16_t v)
    {
        b.push_back ((uint8_t) (v >> 8)); b.push_back ((uint8_t) v);
    }

    void putVarLen (std::vector<uint8_t>& b, uint32_t v)
    {
        uint8_t bytes[5];
        int n = 0;
        bytes[n++] = (uint8_t) (v & 0x7f);
        while ((v >>= 7) != 0)
            bytes[n++] = (uint8_t) ((v & 0x7f) | 0x80);
        while (n > 0)
            b.push_back (bytes[--n]);
    }

    struct Event
    {
        uint32_t tick;
        int order;      // note-offs (0) before note-ons (1) at the same tick
        uint8_t status, data1, data2;
    };
}

std::vector<uint8_t> buildMidiFile (const std::vector<Note>& notes, const MidiWriteOptions& options)
{
    const double bpm = std::clamp (options.bpm > 0.0 ? options.bpm : 120.0, 10.0, 400.0);
    const int ppq = std::clamp (options.ppq, 24, 32767);
    const int channel = std::clamp (options.channel, 0, 15);
    const double ticksPerSecond = bpm / 60.0 * ppq;

    std::vector<Event> events;
    events.reserve (notes.size() * 2);

    for (const auto& n : notes)
    {
        if (n.muted || ! (n.end > n.start) || n.end <= 0.0)
            continue;

        // Skip anything whose tick would not fit in 32 bits rather than writing a wrapped time.
        const double onTicks = std::max (0.0, n.start) * ticksPerSecond;
        const double offTicks = std::max (0.0, n.end) * ticksPerSecond;
        if (! std::isfinite (offTicks) || offTicks >= 4.0e9)
            continue;
        const auto on = (uint32_t) std::llround (onTicks);
        auto off = (uint32_t) std::llround (offTicks);
        if (off <= on)
            off = on + 1;

        const auto pitch = (uint8_t) std::clamp (n.pitch, 0, 127);
        const auto velocity = (uint8_t) std::clamp ((int) std::lround (n.velocity * 127.0f), 1, 127);
        events.push_back ({ on, 1, (uint8_t) (0x90 | channel), pitch, velocity });
        events.push_back ({ off, 0, (uint8_t) (0x80 | channel), pitch, 0 });
    }

    std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
    {
        return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
    });

    std::vector<uint8_t> track;

    // Track name
    track.push_back (0x00); track.push_back (0xff); track.push_back (0x03);
    putVarLen (track, (uint32_t) options.trackName.size());
    track.insert (track.end(), options.trackName.begin(), options.trackName.end());

    // Tempo
    const auto usPerQuarter = (uint32_t) std::llround (60000000.0 / bpm);
    track.push_back (0x00); track.push_back (0xff); track.push_back (0x51); track.push_back (0x03);
    track.push_back ((uint8_t) (usPerQuarter >> 16)); track.push_back ((uint8_t) (usPerQuarter >> 8)); track.push_back ((uint8_t) usPerQuarter);

    // Time signature 4/4
    track.push_back (0x00); track.push_back (0xff); track.push_back (0x58); track.push_back (0x04);
    track.push_back (4); track.push_back (2); track.push_back (24); track.push_back (8);

    // General MIDI program change, so players that honour it pick a similar sound.
    if (options.program >= 0 && options.program <= 127)
    {
        track.push_back (0x00);
        track.push_back ((uint8_t) (0xc0 | channel));
        track.push_back ((uint8_t) options.program);
    }

    uint32_t lastTick = 0;
    for (const auto& e : events)
    {
        putVarLen (track, e.tick - lastTick);
        lastTick = e.tick;
        track.push_back (e.status); track.push_back (e.data1); track.push_back (e.data2);
    }

    // End of track
    track.push_back (0x00); track.push_back (0xff); track.push_back (0x2f); track.push_back (0x00);

    std::vector<uint8_t> file;
    file.reserve (track.size() + 22);
    file.insert (file.end(), { 'M', 'T', 'h', 'd' });
    put32 (file, 6);
    put16 (file, 0);               // format 0
    put16 (file, 1);               // one track
    put16 (file, (uint16_t) ppq);
    file.insert (file.end(), { 'M', 'T', 'r', 'k' });
    put32 (file, (uint32_t) track.size());
    file.insert (file.end(), track.begin(), track.end());
    return file;
}

bool writeMidiFile (const std::string& pathUtf8, const std::vector<Note>& notes, const MidiWriteOptions& options)
{
    const auto bytes = buildMidiFile (notes, options);

    std::FILE* f = nullptr;
   #ifdef _WIN32
    const int wideLength = MultiByteToWideChar (CP_UTF8, 0, pathUtf8.c_str(), -1, nullptr, 0);
    if (wideLength <= 0)
        return false;
    std::wstring wide ((size_t) wideLength, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, pathUtf8.c_str(), -1, wide.data(), wideLength);
    if (_wfopen_s (&f, wide.c_str(), L"wb") != 0)
        f = nullptr;
   #else
    f = std::fopen (pathUtf8.c_str(), "wb");
   #endif

    if (f == nullptr)
        return false;

    const bool ok = std::fwrite (bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose (f) == 0 && ok;
}

//==============================================================================
namespace
{
    struct Reader
    {
        const uint8_t* p;
        const uint8_t* end;

        bool has (size_t n) const { return (size_t) (end - p) >= n; }
        uint8_t u8() { return has (1) ? *p++ : (uint8_t) 0; }
        uint32_t u16() { const uint32_t a = u8(); return (a << 8) | u8(); }
        uint32_t u32() { const uint32_t a = u16(); return (a << 16) | u16(); }

        uint32_t varLen()
        {
            uint32_t v = 0;
            for (int i = 0; i < 4 && has (1); ++i)
            {
                const uint8_t b = u8();
                v = (v << 7) | (b & 0x7fu);
                if ((b & 0x80) == 0)
                    break;
            }
            return v;
        }
    };

    struct TickNote { uint32_t on, off; int pitch, velocity, channel; };
}

bool parseMidiFile (const uint8_t* data, size_t size, ParsedMidi& out)
{
    out = {};
    if (data == nullptr || size < 14)
        return false;

    Reader r { data, data + size };
    if (! (r.u8() == 'M' && r.u8() == 'T' && r.u8() == 'h' && r.u8() == 'd'))
        return false;

    const uint32_t headerLength = r.u32();
    if (headerLength < 6 || ! r.has (headerLength))
        return false;

    out.format = (int) r.u16();
    const int numTracks = (int) r.u16();
    const uint32_t division = r.u16();
    r.p += headerLength - 6;

    if (division & 0x8000u)
        return false;  // SMPTE time is not supported
    out.ppq = (int) division;
    if (out.ppq <= 0)
        return false;

    uint32_t usPerQuarter = 500000;
    bool tempoSeen = false;
    std::vector<TickNote> tickNotes;

    for (int t = 0; t < numTracks && r.has (8); ++t)
    {
        const bool isTrack = r.p[0] == 'M' && r.p[1] == 'T' && r.p[2] == 'r' && r.p[3] == 'k';
        r.p += 4;
        const uint32_t length = r.u32();
        if (! r.has (length))
            return false;

        Reader tr { r.p, r.p + length };
        r.p += length;
        if (! isTrack)
            continue;

        uint32_t tick = 0;
        uint8_t running = 0;
        std::multimap<int, size_t> open;  // (channel << 8 | pitch) -> index in tickNotes

        while (tr.has (1))
        {
            tick += tr.varLen();
            if (! tr.has (1))
                break;

            uint8_t status = *tr.p;
            if (status & 0x80) { ++tr.p; } else { status = running; }
            if ((status & 0x80) == 0)
                return false;

            if (status == 0xff)
            {
                const uint8_t type = tr.u8();
                const uint32_t len = tr.varLen();
                if (! tr.has (len))
                    return false;
                if (type == 0x51 && len == 3 && ! tempoSeen)
                {
                    usPerQuarter = ((uint32_t) tr.p[0] << 16) | ((uint32_t) tr.p[1] << 8) | tr.p[2];
                    tempoSeen = true;
                }
                tr.p += len;
                if (type == 0x2f)
                    break;
            }
            else if (status == 0xf0 || status == 0xf7)
            {
                const uint32_t len = tr.varLen();
                if (! tr.has (len))
                    return false;
                tr.p += len;
            }
            else
            {
                running = status;
                const uint8_t type = status & 0xf0;
                const int channel = status & 0x0f;
                const uint8_t d1 = tr.u8();
                const uint8_t d2 = (type == 0xc0 || type == 0xd0) ? (uint8_t) 0 : tr.u8();
                const int key = (channel << 8) | d1;

                if (type == 0x90 && d2 > 0)
                {
                    tickNotes.push_back ({ tick, tick, d1, d2, channel });
                    open.emplace (key, tickNotes.size() - 1);
                }
                else if (type == 0x80 || (type == 0x90 && d2 == 0))
                {
                    const auto it = open.find (key);
                    if (it != open.end())
                    {
                        tickNotes[it->second].off = tick;
                        open.erase (it);
                    }
                }
            }
        }
    }

    out.bpm = 60000000.0 / (double) usPerQuarter;
    const double secondsPerTick = (double) usPerQuarter / 1e6 / out.ppq;

    std::stable_sort (tickNotes.begin(), tickNotes.end(), [] (const TickNote& a, const TickNote& b) { return a.on < b.on; });
    out.notes.reserve (tickNotes.size());
    for (const auto& n : tickNotes)
    {
        if (n.off <= n.on)
            continue;
        Note note;
        note.start = n.on * secondsPerTick;
        note.end = n.off * secondsPerTick;
        note.pitch = n.pitch;
        note.velocity = (float) n.velocity / 127.0f;
        out.notes.push_back (note);
    }
    if (! tickNotes.empty())
        out.channel = tickNotes.front().channel;

    return true;
}

} // namespace hs
