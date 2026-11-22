#include "LayersBar.h"

#include "FileClipboard.h"
#include "Icons.h"
#include "Theme.h"

namespace humscribe::ui
{
namespace
{
    constexpr int kChipH = 30;
    constexpr int kChipGap = 6;
    constexpr int kLabelW = 58;

    juce::String chipText (const HumScribeProcessor::LayerInfo& l)
    {
        if (l.stem == -2)
            return l.name;
        if (l.stem < 0)
            return l.noteCount > 0 ? l.name + "  " + juce::String (l.noteCount) : l.name;
        if (l.silent)
            return l.name + "  -";
        return l.name + "  " + juce::String (l.noteCount);
    }
}

LayersBar::LayersBar (HumScribeProcessor& p) : processor (p)
{
    setTitle ("Layers");
    setDescription ("The separated layers of the song");
    setTooltip ("Click a layer to see its notes and hear it alone. Drag a layer into your DAW for its MIDI. "
                "Right-click to save its MIDI or audio.");
}

juce::Colour LayersBar::layerColour (int stem)
{
    switch (stem)
    {
        case 0:  return juce::Colour (0xff2ed3b7);   // vocals: the accent
        case 1:  return juce::Colour (0xffb48cff);   // piano
        case 2:  return juce::Colour (0xffffb547);   // drums
        case 3:  return juce::Colour (0xff5aa9ff);   // bass
        case 4:  return juce::Colour (0xffff7eb6);   // other
        case -2: return Colours::text;               // all tracks
        default: return Colours::textDim;            // original song
    }
}

void LayersBar::refresh()
{
    std::vector<Chip> next;
    if (processor.getNumLayers() > 0)
    {
        HumScribeProcessor::LayerInfo all;
        all.name = "All tracks";
        all.stem = -2;
        all.hasAudio = true;
        next.push_back ({ all, {}, -1 });
    }
    for (int i = 0; i < processor.getNumLayers(); ++i)
        next.push_back ({ processor.getLayer (i), {}, i });
    const int nextActive = processor.isShowingAllLayers() ? 0 : processor.getActiveLayer() + 1;

    bool same = next.size() == chips.size() && nextActive == active;
    for (size_t i = 0; same && i < next.size(); ++i)
    {
        const auto& a = next[i].info;
        const auto& b = chips[i].info;
        same = a.name == b.name && a.noteCount == b.noteCount && a.silent == b.silent && a.hasAudio == b.hasAudio;
    }
    if (same)
        return;

    chips = std::move (next);
    active = nextActive;
    layoutChips();
    repaint();
}

void LayersBar::resized()
{
    layoutChips();
}

void LayersBar::layoutChips()
{
    auto r = getLocalBounds().withTrimmedLeft (kLabelW);
    const auto f = font (13.0f, true);
    int totalWanted = 0;
    std::vector<int> wanted;
    for (const auto& c : chips)
    {
        // 10 + 10 padding, 10 dot + 6 gap, 14 speaker + 4 gap, and a little slack for rounding.
        const int w = (int) std::ceil (textWidth (f, chipText (c.info))) + (c.info.hasAudio && c.layer >= 0 ? 60 : 42);
        wanted.push_back (w);
        totalWanted += w + kChipGap;
    }
    // Narrow windows: every chip shrinks by the same factor.
    const double scale = totalWanted > r.getWidth() && totalWanted > 0 ? (double) r.getWidth() / (double) totalWanted : 1.0;
    for (size_t i = 0; i < chips.size(); ++i)
    {
        const int w = juce::jmax (40, (int) std::floor (wanted[i] * scale));
        chips[i].bounds = r.removeFromLeft (w).withSizeKeepingCentre (w, kChipH);
        r.removeFromLeft (juce::jmax (2, (int) std::floor (kChipGap * scale)));
    }
}

juce::Rectangle<int> LayersBar::getChipBounds (int layerIndex) const
{
    for (const auto& c : chips)
        if (c.layer == layerIndex)
            return c.bounds;
    return {};
}

void LayersBar::paint (juce::Graphics& g)
{
    g.setColour (Colours::textFaint);
    g.setFont (font (12.0f, true));
    g.drawText ("LAYERS", getLocalBounds().withWidth (kLabelW - 6), juce::Justification::centredLeft, false);

    for (int i = 0; i < (int) chips.size(); ++i)
    {
        const auto& c = chips[(size_t) i];
        const auto b = c.bounds.toFloat();
        const bool isActive = i == active;
        const bool dim = c.info.silent || (c.info.stem >= 0 && c.info.noteCount == 0 && ! isActive);
        const bool isAll = c.layer < 0;
        const auto colour = layerColour (c.info.stem);

        g.setColour (isActive ? colour.withAlpha (0.18f) : (i == hover ? Colours::raisedHover : Colours::raised));
        g.fillRoundedRectangle (b, Metrics::radiusSm);
        g.setColour (isActive ? colour : Colours::border);
        g.drawRoundedRectangle (b.reduced (0.5f), Metrics::radiusSm, isActive ? 1.5f : 1.0f);

        auto inner = c.bounds.reduced (10, 0);
        const auto dot = inner.removeFromLeft (10).withSizeKeepingCentre (8, 8).toFloat();
        g.setColour (dim ? colour.withAlpha (0.35f) : colour);
        g.fillEllipse (dot);
        inner.removeFromLeft (6);

        // Speaker mark when the layer's audio can be heard.
        if (c.info.hasAudio && ! isAll && inner.getWidth() > 40)
        {
            const auto speaker = inner.removeFromRight (14).withSizeKeepingCentre (14, 14).toFloat();
            drawIcon (g, Icon::Speaker, speaker, (isActive ? Colours::text : Colours::textFaint).withAlpha (dim ? 0.5f : 1.0f));
            inner.removeFromRight (4);
        }

        g.setColour (dim ? Colours::textFaint : (isActive ? Colours::text : Colours::textDim));
        g.setFont (font (13.0f, isActive));
        g.drawFittedText (chipText (c.info), inner, juce::Justification::centredLeft, 1, 0.8f);
    }
}

int LayersBar::chipAt (juce::Point<int> p) const
{
    for (int i = 0; i < (int) chips.size(); ++i)
        if (chips[(size_t) i].bounds.contains (p))
            return i;
    return -1;
}

void LayersBar::mouseMove (const juce::MouseEvent& e)
{
    const int h = chipAt (e.getPosition());
    if (h != hover)
    {
        hover = h;
        setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void LayersBar::mouseExit (const juce::MouseEvent&)
{
    if (hover >= 0)
    {
        hover = -1;
        repaint();
    }
}

void LayersBar::mouseDown (const juce::MouseEvent& e)
{
    pressed = chipAt (e.getPosition());
    dragStarted = false;
    if (pressed >= 0 && e.mods.isPopupMenu())
    {
        if (chips[(size_t) pressed].layer >= 0)
            showMenu (chips[(size_t) pressed].layer);
        pressed = -1;
    }
}

void LayersBar::mouseDrag (const juce::MouseEvent& e)
{
    if (pressed < 0 || dragStarted || e.getDistanceFromDragStart() < 6)
        return;
    dragStarted = true;
    const int layer = chips[(size_t) pressed].layer;
    const auto file = layer < 0 ? processor.createTempMidiFile() : processor.createTempMidiFileForLayer (layer);
    if (file.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}

void LayersBar::mouseUp (const juce::MouseEvent& e)
{
    if (pressed >= 0 && ! dragStarted && chipAt (e.getPosition()) == pressed)
    {
        const int layer = chips[(size_t) pressed].layer;
        if (layer < 0)
            processor.showAllLayers();
        else
            processor.setActiveLayer (layer);
        refresh();
    }
    pressed = -1;
}

void LayersBar::showMenu (int index)
{
    const auto info = processor.getLayer (index);
    juce::PopupMenu m;
    m.addSectionHeader (info.name);
    m.addItem ("Show this layer", index != processor.getActiveLayer(), false, [this, index] { processor.setActiveLayer (index); refresh(); });
    m.addItem ("Save MIDI of this layer...", info.noteCount > 0, false, [this, index] { saveLayerMidi (index); });
    m.addItem ("Copy notes of this layer (paste in FL Studio with Shift+Ctrl+V)", info.noteCount > 0, false, [this, index]
    {
        const auto file = processor.createTempMidiFileForLayer (index);
        juce::MemoryBlock bytes;
        if (file.existsAsFile() && file.loadFileAsData (bytes))
        {
            const auto* p = static_cast<const uint8_t*> (bytes.getData());
            copyMidiToSystemClipboard (file.getFullPathName().toWideCharPointer(), std::vector<uint8_t> (p, p + bytes.getSize()));
        }
    });
    m.addItem ("Save audio of this layer (WAV)...", processor.getLayerAudioFile (index).existsAsFile(), false,
               [this, index] { saveLayerAudio (index); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void LayersBar::saveLayerMidi (int index)
{
    const auto info = processor.getLayer (index);
    const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                           .getChildFile (juce::File::createLegalFileName (processor.getSuggestedMidiName() + " - " + info.name + ".mid"));
    chooser = std::make_unique<juce::FileChooser> ("Save the " + info.name + " layer as MIDI", start, "*.mid");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, index] (const juce::FileChooser& fc)
                          {
                              auto target = fc.getResult();
                              if (target == juce::File())
                                  return;
                              target = target.withFileExtension ("mid");
                              const auto temp = processor.createTempMidiFileForLayer (index);
                              if (temp.existsAsFile())
                                  temp.copyFileTo (target);
                          });
}

void LayersBar::saveLayerAudio (int index)
{
    const auto info = processor.getLayer (index);
    const auto source = processor.getLayerAudioFile (index);
    if (! source.existsAsFile())
        return;
    const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                           .getChildFile (juce::File::createLegalFileName (processor.getSuggestedMidiName() + " - " + info.name + ".wav"));
    chooser = std::make_unique<juce::FileChooser> ("Save the " + info.name + " layer as audio", start, "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [source] (const juce::FileChooser& fc)
                          {
                              auto target = fc.getResult();
                              if (target != juce::File())
                                  source.copyFileTo (target.withFileExtension ("wav"));
                          });
}

} // namespace humscribe::ui
