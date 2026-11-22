// Vector icons drawn in code (no image files). Each icon is designed on a 24 x 24 grid.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace humscribe::ui
{

enum class Icon
{
    Record, Stop, Play, Analyze, Export, Folder, Grip, Undo, Redo, Help, FitView, Sliders,
    ChevronRight, ChevronDown, Close, Check, Warning, Info, Mic, Drum, Note, Piano, Cancel, Follow,
    Minus, Plus, Speaker, SpeakerOff, DragOut, Copy, Wand, FullScreen, ExitFullScreen
};

/** Draws an icon scaled to fit the area. */
void drawIcon (juce::Graphics&, Icon, juce::Rectangle<float> area, juce::Colour colour);

} // namespace humscribe::ui
