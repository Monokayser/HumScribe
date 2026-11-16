#include "NotePlayer.h"

#include <algorithm>
#include <cmath>

namespace humscribe::engine
{

std::unique_ptr<NoteList> NoteList::fromNotes (const std::vector<hs::Note>& notes, hs::Mode kind)
{
    auto list = std::make_unique<NoteList>();
    list->drums = kind == hs::Mode::Drums;
    list->midiChannel = list->drums ? 10 : 1;
    list->items.reserve (notes.size());

    for (const auto& n : notes)
    {
        if (n.muted || ! std::isfinite (n.start) || ! std::isfinite (n.end) || n.end <= n.start)
            continue;   // muted notes are never played

        Item item;
        item.start = std::max (0.0, n.start);
        item.end = std::max (item.start, n.end);
        item.pitch = std::clamp (n.pitch, 0, 127);
        item.velocity = std::isfinite (n.velocity) ? std::clamp (n.velocity, 0.0f, 1.0f) : 0.8f;
        list->items.push_back (item);
        list->lastEnd = std::max (list->lastEnd, item.end);
    }

    std::stable_sort (list->items.begin(), list->items.end(), [] (const Item& a, const Item& b)
    {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });

    return list;
}

//==============================================================================
bool NoteEventBuffer::add (const NoteEvent& e) noexcept
{
    if (count >= kCapacity)
    {
        ++dropped;
        return false;
    }

    events[(size_t) count++] = e;
    return true;
}

void NoteEventBuffer::sortByTime() noexcept
{
    // Insertion sort: stable, allocation-free, and the list is short and nearly sorted.
    for (int i = 1; i < count; ++i)
    {
        const auto e = events[(size_t) i];
        int j = i - 1;
        while (j >= 0 && events[(size_t) j].offset > e.offset)
        {
            events[(size_t) j + 1] = events[(size_t) j];
            --j;
        }
        events[(size_t) j + 1] = e;
    }
}

//==============================================================================
void NotePlayer::prepare (double newSampleRate) noexcept
{
    // Sounding notes keep their identity; only their end positions are rescaled.
    const double ratio = (sampleRate > 0.0 && newSampleRate > 0.0) ? newSampleRate / sampleRate : 1.0;
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;

    for (int i = 0; i < numActive; ++i)
        active[(size_t) i].endSample = (int64_t) std::llround ((double) active[(size_t) i].endSample * ratio);
}

int NotePlayer::findActive (int channel, int pitch) const noexcept
{
    for (int i = 0; i < numActive; ++i)
        if (active[(size_t) i].channel == channel && active[(size_t) i].pitch == pitch)
            return i;
    return -1;
}

void NotePlayer::removeActive (int index) noexcept
{
    active[(size_t) index] = active[(size_t) (numActive - 1)];
    --numActive;
}

void NotePlayer::setList (const NoteList* newList) noexcept
{
    list = newList;

    for (int i = 0; i < numActive; ++i)
    {
        auto& a = active[(size_t) i];
        bool found = false;

        if (list != nullptr && a.channel == list->midiChannel)
        {
            const auto& items = list->items;
            auto it = std::lower_bound (items.begin(), items.end(), a.start - 1.0e-6,
                                        [] (const NoteList::Item& item, double t) { return item.start < t; });

            for (; it != items.end() && it->start <= a.start + 1.0e-6; ++it)
            {
                if (it->pitch == a.pitch)
                {
                    a.endSample = std::max ((int64_t) std::llround (it->start * sampleRate) + 1,
                                            (int64_t) std::llround (it->end * sampleRate));
                    found = true;
                    break;
                }
            }
        }

        if (! found)
            a.endSample = -1;   // gone or changed: end it at the start of the next block
    }
}

void NotePlayer::allNotesOff (int offset, NoteEventBuffer& out) noexcept
{
    for (int i = 0; i < numActive; ++i)
    {
        const auto& a = active[(size_t) i];
        out.add ({ offset, false, a.channel, a.pitch, 0.0f, a.drum });
    }
    numActive = 0;
}

void NotePlayer::process (int64_t blockStart, int numSamples, NoteEventBuffer& out) noexcept
{
    if (numSamples <= 0)
        return;

    const int64_t blockEnd = blockStart + numSamples;

    auto endsDue = [&]
    {
        for (int i = numActive; --i >= 0;)
        {
            const auto& a = active[(size_t) i];
            if (a.endSample < blockEnd)
            {
                const auto offset = (int) std::clamp<int64_t> (a.endSample - blockStart, 0, numSamples - 1);
                // Never forget a sounding note: if the off cannot be queued it is retried next block.
                if (out.add ({ offset, false, a.channel, a.pitch, 0.0f, a.drum }))
                    removeActive (i);
            }
        }
    };

    // 1. Note-offs first, so a repeated pitch is released before it is struck again.
    endsDue();

    // 2. Note-ons starting in this block.
    if (list != nullptr && ! list->items.empty())
    {
        const auto& items = list->items;
        const double fromSeconds = ((double) blockStart - 0.5) / sampleRate;
        auto it = std::lower_bound (items.begin(), items.end(), fromSeconds,
                                    [] (const NoteList::Item& item, double t) { return item.start < t; });

        bool startedAny = false;

        for (; it != items.end(); ++it)
        {
            const auto startSample = (int64_t) std::llround (it->start * sampleRate);
            if (startSample >= blockEnd)
                break;
            if (startSample < blockStart)
                continue;

            const int offset = (int) (startSample - blockStart);

            const int existing = findActive (list->midiChannel, it->pitch);
            if (existing >= 0)
            {
                if (! out.add ({ offset, false, list->midiChannel, it->pitch, 0.0f, list->drums }))
                    continue;   // keep the sounding note; it ends normally later
                removeActive (existing);
            }

            // A note is only started when there is room left in this block for the note-offs of
            // every sounding note including itself, so a dense block can drop note-ons (they are
            // simply not played) but can never leave a key stuck.
            if (numActive >= kMaxActive || out.freeSlots() < numActive + 2)
                continue;

            if (! out.add ({ offset, true, list->midiChannel, it->pitch, it->velocity, list->drums }))
                continue;

            Active a;
            a.channel = list->midiChannel;
            a.pitch = it->pitch;
            a.start = it->start;
            a.drum = list->drums;
            a.endSample = std::max (startSample + 1, (int64_t) std::llround (it->end * sampleRate));
            active[(size_t) numActive++] = a;
            startedAny = true;
        }

        // 3. Very short notes that start and end inside this same block.
        if (startedAny)
            endsDue();
    }

    out.sortByTime();
}

} // namespace humscribe::engine
