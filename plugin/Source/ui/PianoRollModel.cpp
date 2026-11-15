#include "PianoRollModel.h"

#include <algorithm>
#include <cmath>

namespace humscribe::ui
{

//==============================================================================
void RowMap::setPitched()
{
    drums = false;
    rowPitches.resize (128);
    for (int row = 0; row < 128; ++row)
    {
        rowPitches[(size_t) row] = 127 - row;
        pitchToRow[(size_t) (127 - row)] = row;
    }
}

void RowMap::setDrums (const std::vector<hs::Note>& notes)
{
    drums = true;
    rowPitches.clear();
    pitchToRow.fill (-1);

    for (int c = 0; c < hs::kNumDrumClasses; ++c)
    {
        const int pitch = hs::drumClassToMidi ((hs::DrumClass) c);
        pitchToRow[(size_t) pitch] = (int) rowPitches.size();
        rowPitches.push_back (pitch);
    }

    // Any other pitch present gets its own lane below the named ones, in ascending order.
    std::array<bool, 128> extra {};
    for (const auto& n : notes)
        if (n.pitch >= 0 && n.pitch < 128 && pitchToRow[(size_t) n.pitch] < 0)
            extra[(size_t) n.pitch] = true;

    for (int p = 0; p < 128; ++p)
        if (extra[(size_t) p])
        {
            pitchToRow[(size_t) p] = (int) rowPitches.size();
            rowPitches.push_back (p);
        }
}

int RowMap::pitchForRow (int row) const noexcept
{
    if (row < 0 || row >= (int) rowPitches.size())
        return -1;
    return rowPitches[(size_t) row];
}

int RowMap::rowForPitch (int pitch) const noexcept
{
    if (pitch < 0 || pitch > 127)
        return -1;
    return pitchToRow[(size_t) pitch];
}

juce::String RowMap::getRowName (int row) const
{
    const int pitch = pitchForRow (row);
    if (pitch < 0)
        return {};

    if (! drums)
        return pitchName (pitch);

    if (row < kNumNamedDrumLanes)
        return hs::drumClassName ((hs::DrumClass) row);

    return gmDrumName (pitch);
}

bool RowMap::isBlackKeyRow (int row) const noexcept
{
    if (drums)
        return false;
    const int pc = pitchForRow (row) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

bool RowMap::isOctaveStartRow (int row) const noexcept
{
    return ! drums && pitchForRow (row) % 12 == 0;
}

//==============================================================================
double snapToGrid (double seconds, double gridSeconds) noexcept
{
    if (! (gridSeconds > 0.0))
        return seconds;
    return std::round (seconds / gridSeconds) * gridSeconds;
}

double snappedDelta (double anchor, double rawDelta, double gridSeconds, bool snapEnabled) noexcept
{
    if (! snapEnabled || ! (gridSeconds > 0.0))
        return rawDelta;
    return snapToGrid (anchor + rawDelta, gridSeconds) - anchor;
}

float minimumNoteWidth (bool drums) noexcept
{
    return drums ? 10.0f : 3.0f;
}

juce::Rectangle<float> noteBounds (const hs::Note& n, const TimeAxis& t, const RowMap& rows, const RowAxis& ra, bool drums)
{
    const int row = rows.rowForPitch (n.pitch);
    if (row < 0)
        return {};

    const float x0 = t.toX (n.start);
    const float x1 = juce::jmax (t.toX (n.end), x0 + minimumNoteWidth (drums));
    const float y = ra.rowTop (row);
    if (drums)
    {
        // Hits are compact blocks centred in their lane, so neighbouring lanes stay distinct.
        const float h = juce::jmax (4.0f, juce::jmin (ra.rowHeight - 4.0f, ra.rowHeight * 0.62f));
        return { x0, y + (ra.rowHeight - h) * 0.5f, x1 - x0, h };
    }
    return { x0, y + 1.0f, x1 - x0, juce::jmax (1.0f, ra.rowHeight - 2.0f) };
}

int firstPossiblyVisible (const std::vector<hs::Note>& notes, double startSeconds, double maxNoteLength)
{
    const double from = startSeconds - maxNoteLength;
    const auto it = std::lower_bound (notes.begin(), notes.end(), from,
                                      [] (const hs::Note& n, double t) { return n.start < t; });
    return (int) std::distance (notes.begin(), it);
}

Hit hitTest (const std::vector<hs::Note>& notes, double maxNoteLength, const TimeAxis& t, const RowMap& rows,
             const RowAxis& ra, juce::Point<float> p, float edgePixels)
{
    Hit hit;
    if (notes.empty())
        return hit;

    const bool drums = rows.isDrums();
    const double slack = t.secondsForWidth (minimumNoteWidth (drums) + 1.0f);
    const double time = t.toSeconds (p.x);
    const int first = firstPossiblyVisible (notes, time - slack, maxNoteLength);

    // Later notes are drawn on top, so the last match wins.
    for (int i = first; i < (int) notes.size(); ++i)
    {
        const auto& n = notes[(size_t) i];
        if (n.start > time + slack)
            break;

        const auto r = noteBounds (n, t, rows, ra, drums);
        if (r.isEmpty() || ! r.expanded (0.0f, 1.0f).contains (p))
            continue;

        hit.index = i;
        hit.zone = HitZone::Body;

        // Drum hits are points in time, so they are only moved, never resized.
        if (! drums)
        {
            const float edge = juce::jmin (edgePixels, juce::jmax (2.0f, r.getWidth() * 0.25f));
            if (p.x < r.getX() + edge)
                hit.zone = HitZone::LeftEdge;
            else if (p.x > r.getRight() - edge)
                hit.zone = HitZone::RightEdge;
        }
    }

    return hit;
}

std::vector<int> notesInRect (const std::vector<hs::Note>& notes, double maxNoteLength, const TimeAxis& t,
                              const RowMap& rows, const RowAxis& ra, juce::Rectangle<float> r)
{
    std::vector<int> result;
    const bool drums = rows.isDrums();
    const double slack = t.secondsForWidth (minimumNoteWidth (drums));
    const double t0 = t.toSeconds (r.getX()) - slack;
    const double t1 = t.toSeconds (r.getRight());

    for (int i = firstPossiblyVisible (notes, t0, maxNoteLength); i < (int) notes.size(); ++i)
    {
        const auto& n = notes[(size_t) i];
        if (n.start > t1)
            break;
        if (noteBounds (n, t, rows, ra, drums).intersects (r))
            result.push_back (i);
    }
    return result;
}

std::vector<int> remapSelection (const std::vector<hs::Note>& notes, std::vector<hs::Note> sel)
{
    std::vector<int> result;
    if (sel.empty() || notes.empty())
        return result;

    auto keyLess = [] (const hs::Note& a, const hs::Note& b)
    {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    };
    auto keyEqual = [] (const hs::Note& a, const hs::Note& b) { return a.start == b.start && a.pitch == b.pitch; };
    auto fullEqual = [] (const hs::Note& a, const hs::Note& b)
    {
        return a.start == b.start && a.end == b.end && a.pitch == b.pitch
            && a.velocity == b.velocity && a.confidence == b.confidence;
    };

    std::sort (sel.begin(), sel.end(), keyLess);
    std::vector<bool> used (sel.size(), false);
    result.reserve (sel.size());

    size_t j = 0;
    for (size_t i = 0; i < notes.size(); ++i)
    {
        while (j < sel.size() && (used[j] || keyLess (sel[j], notes[i])))
            ++j;
        if (j == sel.size())
            break;

        for (size_t k = j; k < sel.size() && keyEqual (sel[k], notes[i]); ++k)
        {
            if (! used[k] && fullEqual (sel[k], notes[i]))
            {
                used[k] = true;
                result.push_back ((int) i);
                break;
            }
        }
    }

    return result;
}

double longestNote (const std::vector<hs::Note>& notes) noexcept
{
    double m = 0.0;
    for (const auto& n : notes)
        m = std::max (m, n.end - n.start);
    return m;
}

juce::String pitchName (int midiPitch)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int p = juce::jlimit (0, 127, midiPitch);
    return juce::String (names[p % 12]) + juce::String (p / 12 - 1);
}

juce::String gmDrumName (int midiPitch)
{
    static const char* names[] = {
        "Acoustic Kick", "Kick", "Side Stick", "Snare", "Clap", "Electric Snare", "Low Floor Tom",
        "Closed Hat", "High Floor Tom", "Pedal Hat", "Low Tom", "Open Hat", "Low-Mid Tom", "Hi-Mid Tom",
        "Crash", "High Tom", "Ride", "China", "Ride Bell", "Tambourine", "Splash", "Cowbell", "Crash 2",
        "Vibraslap", "Ride 2", "Hi Bongo", "Low Bongo", "Mute Conga", "Open Conga", "Low Conga",
        "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa", "Maracas", "Short Whistle",
        "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "Hi Wood Block", "Low Wood Block",
        "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle"
    };

    if (midiPitch >= 35 && midiPitch <= 81)
        return names[midiPitch - 35];
    return "Note " + juce::String (midiPitch);
}

hs::Note sanitisedNote (hs::Note n)
{
    if (! std::isfinite (n.start) || n.start < 0.0) n.start = 0.0;
    if (! std::isfinite (n.end) || n.end < n.start + 0.005) n.end = n.start + 0.005;
    n.pitch = juce::jlimit (0, 127, n.pitch);
    n.velocity = juce::jlimit (1.0f / 127.0f, 1.0f, std::isfinite (n.velocity) ? n.velocity : 0.8f);
    n.confidence = juce::jlimit (0.0f, 1.0f, std::isfinite (n.confidence) ? n.confidence : 1.0f);
    return n;
}

} // namespace humscribe::ui
