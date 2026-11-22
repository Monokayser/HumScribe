// Schedules the document's notes as sample-accurate note on/off events during playback.
// NoteList is built on the message thread and handed to the audio thread (RtHandoff);
// NotePlayer runs on the audio thread only and never allocates.
#pragma once

#include "hs/Types.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace humscribe::engine
{

struct NoteList
{
    struct Item
    {
        double start = 0.0, end = 0.0;  // seconds
        int pitch = 60;
        float velocity = 0.8f;          // 0..1
        int channel = 1;                // 1-based MIDI channel (10 for drums)
        bool drum = false;              // General MIDI drum note (preview drum kit)
    };

    std::vector<Item> items;  // sorted by start, then pitch
    int midiChannel = 1;      // 1-based (10 for drums)
    bool drums = false;
    double lastEnd = 0.0;

    static std::unique_ptr<NoteList> fromNotes (const std::vector<hs::Note>& notes, hs::Mode kind);

    /** Several layers played together ("All tracks"): each layer keeps its kind (drums on channel 10,
        the pitched layers on channels 1, 2, 3...). */
    struct Layer { const std::vector<hs::Note>* notes = nullptr; hs::Mode kind = hs::Mode::Instrument; };
    static std::unique_ptr<NoteList> fromLayers (const std::vector<Layer>& layers);
};

struct NoteEvent
{
    int offset = 0;       // sample offset in the block
    bool on = false;
    int channel = 1;      // 1-based
    int pitch = 60;
    float velocity = 0.0f;
    bool drum = false;
};

/** Fixed-capacity, offset-ordered event list for one block. */
class NoteEventBuffer
{
public:
    static constexpr int kCapacity = 1024;

    void clear() noexcept { count = 0; }
    bool add (const NoteEvent& e) noexcept;        // false when full
    void sortByTime() noexcept;                    // stable: offs added first stay first
    int size() const noexcept { return count; }
    int freeSlots() const noexcept { return kCapacity - count; }
    const NoteEvent& operator[] (int i) const noexcept { return events[(size_t) i]; }
    int getNumDropped() const noexcept { return dropped; }

private:
    std::array<NoteEvent, kCapacity> events {};
    int count = 0;
    int dropped = 0;
};

class NotePlayer
{
public:
    void prepare (double sampleRate) noexcept;

    /** New note list (edits during playback). Sounding notes that still exist keep playing with
        their new end; notes that were removed or changed end at the start of the next block. */
    void setList (const NoteList* list) noexcept;

    /** Events for samples [blockStart, blockStart + numSamples) of the timeline. */
    void process (int64_t blockStart, int numSamples, NoteEventBuffer& out) noexcept;

    /** Note-offs for everything sounding, at the given offset. */
    void allNotesOff (int offset, NoteEventBuffer& out) noexcept;

    int getNumActive() const noexcept { return numActive; }

private:
    struct Active
    {
        int channel = 1, pitch = 60;
        double start = 0.0;
        int64_t endSample = 0;
        bool drum = false;
    };

    void removeActive (int index) noexcept;
    int findActive (int channel, int pitch) const noexcept;

    static constexpr int kMaxActive = 256;
    std::array<Active, kMaxActive> active {};
    int numActive = 0;
    const NoteList* list = nullptr;
    double sampleRate = 44100.0;
};

} // namespace humscribe::engine
