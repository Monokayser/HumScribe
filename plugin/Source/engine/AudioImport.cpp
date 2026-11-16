#include "AudioImport.h"

namespace humscribe::engine
{

Mp3Gapless readMp3Gapless (const juce::File& file)
{
    Mp3Gapless result;

    juce::FileInputStream in (file);
    if (! in.openedOk())
        return result;

    // The tag sits in the first frame, after any ID3v2 tag: 64 KB covers ID3 tags with small cover art;
    // larger tags are skipped by their declared size.
    juce::MemoryBlock head;
    in.readIntoMemoryBlock (head, 65536);
    auto* b = static_cast<const juce::uint8*> (head.getData());
    size_t size = head.getSize();
    size_t pos = 0;

    if (size >= 10 && b[0] == 'I' && b[1] == 'D' && b[2] == '3')
    {
        const size_t tagSize = ((size_t) (b[6] & 0x7f) << 21) | ((size_t) (b[7] & 0x7f) << 14)
                             | ((size_t) (b[8] & 0x7f) << 7) | (size_t) (b[9] & 0x7f);
        pos = 10 + tagSize + ((b[5] & 0x10) ? 10 : 0);
        if (pos + 512 > size)
        {
            if (! in.setPosition ((juce::int64) pos))
                return result;
            head.reset();
            in.readIntoMemoryBlock (head, 8192);
            b = static_cast<const juce::uint8*> (head.getData());
            size = head.getSize();
            pos = 0;
        }
    }

    // First frame sync.
    while (pos + 4 < size && ! (b[pos] == 0xff && (b[pos + 1] & 0xe0) == 0xe0))
        ++pos;
    if (pos + 200 >= size)
        return result;

    // "Xing" (VBR) or "Info" (CBR) lies within the first ~40 bytes after the side information.
    size_t xing = 0;
    for (size_t i = pos + 4; i < pos + 64 && i + 4 < size; ++i)
    {
        if ((b[i] == 'X' && b[i + 1] == 'i' && b[i + 2] == 'n' && b[i + 3] == 'g')
            || (b[i] == 'I' && b[i + 1] == 'n' && b[i + 2] == 'f' && b[i + 3] == 'o'))
        {
            xing = i;
            break;
        }
    }
    if (xing == 0 || xing + 8 > size)
        return result;

    const juce::uint32 flags = ((juce::uint32) b[xing + 4] << 24) | ((juce::uint32) b[xing + 5] << 16)
                             | ((juce::uint32) b[xing + 6] << 8) | b[xing + 7];
    size_t tag = xing + 8;
    if (flags & 1) tag += 4;    // frame count
    if (flags & 2) tag += 4;    // byte count
    if (flags & 4) tag += 100;  // seek table
    if (flags & 8) tag += 4;    // quality

    // LAME-style extension: 9-byte encoder string, then the delay/padding triplet at +21.
    if (tag + 24 > size)
        return result;
    const bool lameLike = (b[tag] == 'L' && b[tag + 1] == 'A' && b[tag + 2] == 'M' && b[tag + 3] == 'E')
                       || (b[tag] == 'L' && b[tag + 1] == 'a' && b[tag + 2] == 'v')     // ffmpeg: Lavc / Lavf
                       || (b[tag] == 'G' && b[tag + 1] == 'O' && b[tag + 2] == 'G' && b[tag + 3] == 'O');
    if (! lameLike)
        return result;

    const int delay = ((int) b[tag + 21] << 4) | (b[tag + 22] >> 4);
    const int padding = ((int) (b[tag + 22] & 0x0f) << 8) | b[tag + 23];
    if (delay > 4096 || padding > 4096)
        return result;   // implausible: not a real gapless tag

    result.found = true;
    result.encoderDelay = delay;
    result.padding = padding;

    // Exact length: frame count x samples per frame (layer III: 1152 for MPEG-1, 576 for MPEG-2/2.5).
    if (flags & 1)
    {
        const juce::int64 frames = ((juce::int64) b[xing + 8] << 24) | ((juce::int64) b[xing + 9] << 16)
                                 | ((juce::int64) b[xing + 10] << 8) | b[xing + 11];
        const bool mpeg1 = (b[pos + 1] & 0x18) == 0x18;
        const juce::int64 total = frames * (mpeg1 ? 1152 : 576) - delay - padding;
        if (frames > 0 && total > 0)
            result.validSamples = total;
    }
    return result;
}

} // namespace humscribe::engine
