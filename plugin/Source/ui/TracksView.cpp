#include "TracksView.h"

#include "Icons.h"
#include "LayersBar.h"
#include "Theme.h"

namespace humscribe::ui
{
namespace
{
    constexpr int kRulerH = 24;
    constexpr int kHeaderW = 168;
    constexpr int kButton = 24;

    juce::String rowCaption (const HumScribeProcessor::LayerInfo& l)
    {
        if (l.stem < 0)
            return "the whole song";
        if (l.silent)
            return "almost silent";
        return juce::String (l.noteCount) + (l.mode == hs::Mode::Drums ? " hits" : " notes");
    }
}

TracksView::TracksView (HumScribeProcessor& p) : processor (p)
{
    setTitle ("All tracks");
    setDescription ("The original song and every separated layer, side by side");
}

void TracksView::refresh()
{
    // A cheap signature of what is shown: layer count, note counts, playback choices, length.
    juce::uint64 sig = (juce::uint64) processor.getNumLayers();
    for (int i = 0; i < processor.getNumLayers(); ++i)
    {
        const auto l = processor.getLayer (i);
        const auto pb = processor.getLayerPlayback (i);
        sig = sig * 1000003u + (juce::uint64) l.noteCount * 4u + (pb.audio ? 1u : 0u) + (pb.notes ? 2u : 0u);
    }
    sig = sig * 1000003u + processor.getDocument().getRevision() + (juce::uint64) processor.getActiveLayer() * 7919u;
    const double length = juce::jmax (1.0, processor.getTimelineLengthSeconds());
    sig = sig * 1000003u + (juce::uint64) (length * 1000.0);
    if (sig == signature && ! rows.empty())
        return;
    signature = sig;
    duration = length;

    rows.clear();
    const int n = processor.getNumLayers();
    // The original song on top, then the layers in their usual order.
    for (int i = n - 1; i >= 0; --i)
        if (processor.getLayer (i).stem < 0)
            rows.push_back ({ i });
    for (int i = 0; i < n; ++i)
        if (processor.getLayer (i).stem >= 0)
            rows.push_back ({ i });

    for (auto& r : rows)
    {
        r.info = processor.getLayer (r.index);
        r.playback = processor.getLayerPlayback (r.index);
        r.notes = processor.getLayerNotes (r.index);
        int lo = 127, hi = 0;
        for (const auto& note : r.notes)
        {
            lo = juce::jmin (lo, note.pitch);
            hi = juce::jmax (hi, note.pitch);
        }
        if (lo > hi)
        {
            lo = 48;
            hi = 72;
        }
        r.lowPitch = lo - 1;
        r.highPitch = juce::jmax (hi + 1, r.lowPitch + 12);
    }
    layoutRows();
    computeWaveforms();
    repaint();
}

void TracksView::updateLive()
{
    const double now = processor.getPlayheadSeconds();
    if (std::abs (now - playhead) < 1.0e-4)
        return;
    const float oldX = xAtSeconds (playhead), newX = xAtSeconds (now);
    playhead = now;
    repaint (juce::Rectangle<float> (oldX - 2.0f, 0.0f, 4.0f, (float) getHeight()).toNearestInt());
    repaint (juce::Rectangle<float> (newX - 2.0f, 0.0f, 4.0f, (float) getHeight()).toNearestInt());
}

void TracksView::resized()
{
    layoutRows();
    computeWaveforms();
}

void TracksView::layoutRows()
{
    auto r = getLocalBounds();
    ruler = r.removeFromTop (kRulerH).withTrimmedLeft (kHeaderW);
    lanesArea = r;
    if (rows.empty())
        return;
    const int rowH = juce::jmax (36, r.getHeight() / (int) rows.size());
    for (auto& row : rows)
    {
        row.bounds = r.removeFromTop (rowH);
        auto b = row.bounds;
        row.header = b.removeFromLeft (kHeaderW);
        row.lane = b.reduced (0, 3);
        auto h = row.header.reduced (10, 0);
        auto buttons = h.removeFromRight (2 * kButton + 4);
        row.notesButton = buttons.removeFromRight (kButton).withSizeKeepingCentre (kButton, kButton);
        buttons.removeFromRight (4);
        row.audioButton = buttons.removeFromRight (kButton).withSizeKeepingCentre (kButton, kButton);
        row.nameArea = h.withTrimmedRight (6);
    }
}

void TracksView::computeWaveforms()
{
    for (auto& row : rows)
    {
        const int bins = juce::jmax (1, row.lane.getWidth());
        processor.getLayerWaveformPeaks (row.index, 0.0, duration, bins, row.mins, row.maxs);
    }
}

double TracksView::secondsAtX (float x) const
{
    const float w = (float) juce::jmax (1, lanesArea.getWidth() - kHeaderW);
    return juce::jlimit (0.0, duration, (double) (x - (float) (lanesArea.getX() + kHeaderW)) / w * duration);
}

float TracksView::xAtSeconds (double seconds) const
{
    const float w = (float) juce::jmax (1, lanesArea.getWidth() - kHeaderW);
    return (float) (lanesArea.getX() + kHeaderW) + (float) (seconds / juce::jmax (1.0e-6, duration)) * w;
}

juce::Rectangle<int> TracksView::getLaneBounds (int layerIndex) const
{
    for (const auto& r : rows)
        if (r.index == layerIndex)
            return r.lane;
    return {};
}

juce::Rectangle<int> TracksView::getAudioButtonBounds (int layerIndex) const
{
    for (const auto& r : rows)
        if (r.index == layerIndex)
            return r.audioButton;
    return {};
}

juce::Rectangle<int> TracksView::getNotesButtonBounds (int layerIndex) const
{
    for (const auto& r : rows)
        if (r.index == layerIndex)
            return r.info.stem >= 0 ? r.notesButton : juce::Rectangle<int>();
    return {};
}

juce::Rectangle<int> TracksView::getNameBounds (int layerIndex) const
{
    for (const auto& r : rows)
        if (r.index == layerIndex)
            return r.nameArea;
    return {};
}

void TracksView::paint (juce::Graphics& g)
{
    g.fillAll (Colours::surface);

    // Ruler: seconds, with a step that keeps labels apart.
    g.setColour (Colours::raised);
    g.fillRect (ruler.withX (0).withWidth (getWidth()));
    g.setColour (Colours::textFaint);
    g.setFont (font (11.0f));
    g.drawText ("Track", juce::Rectangle<int> (10, 0, kHeaderW - 10, kRulerH), juce::Justification::centredLeft, false);
    const double pxPerSecond = (double) ruler.getWidth() / juce::jmax (1.0e-6, duration);
    double step = 1.0;
    for (double s : { 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0 })
        if (s * pxPerSecond >= 60.0) { step = s; break; }
    for (double t = 0.0; t <= duration + 1.0e-9; t += step)
    {
        const float x = xAtSeconds (t);
        g.setColour (Colours::rollBar);
        g.drawVerticalLine ((int) x, (float) kRulerH, (float) getHeight());
        g.setColour (Colours::textFaint);
        const int secs = (int) std::lround (t);
        g.drawText (juce::String (secs / 60) + ":" + juce::String (secs % 60).paddedLeft ('0', 2),
                    juce::Rectangle<int> ((int) x + 3, 0, 50, kRulerH), juce::Justification::centredLeft, false);
    }

    for (const auto& row : rows)
    {
        const auto colour = LayersBar::layerColour (row.info.stem);
        const bool dim = row.info.silent;

        // Header
        g.setColour (Colours::raised);
        g.fillRect (row.header);
        g.setColour (Colours::border);
        g.drawHorizontalLine (row.bounds.getBottom() - 1, 0.0f, (float) getWidth());
        g.setColour (colour.withAlpha (dim ? 0.4f : 1.0f));
        g.fillRect (row.header.withWidth (4));
        auto text = row.nameArea;
        g.setColour (dim ? Colours::textFaint : Colours::text);
        g.setFont (font (13.0f, true));
        g.drawFittedText (row.info.name, text.removeFromTop (text.getHeight() / 2 + 2).withTrimmedTop (2),
                          juce::Justification::bottomLeft, 1, 0.8f);
        g.setColour (Colours::textFaint);
        g.setFont (font (11.0f));
        g.drawFittedText (rowCaption (row.info), text, juce::Justification::topLeft, 1, 0.8f);

        // Playback buttons: audio (speaker), notes (note).
        auto drawToggle = [&g, &colour] (juce::Rectangle<int> b, Icon icon, bool on, bool enabled)
        {
            if (b.isEmpty())
                return;
            g.setColour (on ? colour.withAlpha (0.22f) : Colours::surface);
            g.fillRoundedRectangle (b.toFloat(), 5.0f);
            g.setColour (on ? colour : Colours::border);
            g.drawRoundedRectangle (b.toFloat().reduced (0.5f), 5.0f, 1.0f);
            drawIcon (g, icon, b.toFloat().reduced (5.0f), (on ? Colours::text : Colours::textFaint).withAlpha (enabled ? 1.0f : 0.4f));
        };
        drawToggle (row.audioButton, row.playback.audio ? Icon::Speaker : Icon::SpeakerOff, row.playback.audio, row.info.hasAudio);
        if (row.info.stem >= 0)
            drawToggle (row.notesButton, Icon::Note, row.playback.notes, row.info.noteCount > 0);

        // Waveform
        const auto lane = row.lane.toFloat();
        const float mid = lane.getCentreY();
        const float half = lane.getHeight() * 0.45f;
        float peak = 1.0e-3f;
        for (size_t i = 0; i < row.maxs.size(); ++i)
            peak = juce::jmax (peak, row.maxs[i], -row.mins[i]);
        const float scale = juce::jmin (6.0f, 0.9f / peak);   // quiet layers drawn larger, like the main waveform
        g.setColour (colour.withAlpha (row.playback.audio ? 0.45f : 0.22f));
        for (size_t i = 0; i < row.maxs.size(); ++i)
        {
            const float x = lane.getX() + (float) i;
            const float top = mid - juce::jmin (1.0f, row.maxs[i] * scale) * half;
            const float bottom = mid - juce::jmax (-1.0f, row.mins[i] * scale) * half;
            g.drawVerticalLine ((int) x, top, juce::jmax (top + 1.0f, bottom));
        }

        // Notes over the waveform, by pitch within the layer's range.
        if (! row.notes.empty())
        {
            const float range = (float) juce::jmax (1, row.highPitch - row.lowPitch);
            const float noteH = juce::jlimit (2.0f, 6.0f, lane.getHeight() / range);
            g.setColour (colour.withAlpha (row.playback.notes || row.info.stem < 0 ? 0.95f : 0.4f));
            for (const auto& n : row.notes)
            {
                if (n.muted)
                    continue;
                const float x0 = xAtSeconds (n.start), x1 = juce::jmax (x0 + 2.0f, xAtSeconds (n.end));
                const float y = lane.getBottom() - (float) (n.pitch - row.lowPitch) / range * lane.getHeight();
                g.fillRect (juce::Rectangle<float> (x0, y - noteH * 0.5f, x1 - x0, noteH));
            }
        }
    }

    // Playhead
    const float x = xAtSeconds (playhead);
    g.setColour (Colours::text);
    g.drawVerticalLine ((int) x, 0.0f, (float) getHeight());

    if (rows.empty())
    {
        g.setColour (Colours::textFaint);
        g.setFont (font (14.0f));
        g.drawText ("Separate a song into layers to see all of its tracks here.", getLocalBounds(), juce::Justification::centred);
    }
}

void TracksView::mouseMove (const juce::MouseEvent& e)
{
    bool hand = false;
    for (const auto& r : rows)
        hand = hand || r.audioButton.contains (e.getPosition()) || (r.info.stem >= 0 && r.notesButton.contains (e.getPosition()))
                    || r.nameArea.contains (e.getPosition());
    setMouseCursor (hand ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void TracksView::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    for (const auto& r : rows)
    {
        if (r.audioButton.contains (p))
        {
            auto pb = r.playback;
            pb.audio = ! pb.audio;
            processor.setLayerPlayback (r.index, pb);
            refresh();
            return;
        }
        if (r.info.stem >= 0 && r.notesButton.contains (p))
        {
            auto pb = r.playback;
            pb.notes = ! pb.notes;
            processor.setLayerPlayback (r.index, pb);
            refresh();
            return;
        }
        if (r.nameArea.contains (p) || (r.lane.contains (p) && e.getNumberOfClicks() > 1))
        {
            processor.setActiveLayer (r.index);   // open it in the piano roll
            return;
        }
    }
    if (p.x >= lanesArea.getX() + kHeaderW)
    {
        processor.setPlayheadSeconds (secondsAtX ((float) p.x));
        updateLive();
    }
}

} // namespace humscribe::ui
