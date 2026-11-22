// All plugin parameters in one place. Stored in the AudioProcessorValueTreeState,
// so they are saved with the DAW project and with presets.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace humscribe
{

/** What the user is feeding in. Matches the four mode buttons in the UI. */
enum class InputMode : int { Voice = 0, Drums, Instrument, Import };

/** How an imported file should be analysed (Import mode only). */
enum class ImportContent : int { Polyphonic = 0, Melody, Drums, Layers };   // Layers: separate the song first

enum class TempoMode : int { Auto = 0, Manual };

namespace ParamID
{
    // Session
    inline constexpr const char* mode             = "mode";              // choice: InputMode
    inline constexpr const char* importContent    = "importContent";     // choice: ImportContent

    // Detection (changing any of these re-detects notes instantly from the stored analysis)
    inline constexpr const char* sensitivity      = "sensitivity";       // 0..1
    inline constexpr const char* minNoteMs        = "minNoteMs";         // 30..400 ms
    inline constexpr const char* smoothing        = "smoothing";         // 0..1 (voice)
    inline constexpr const char* splitRepeated    = "splitRepeated";     // bool (voice)
    inline constexpr const char* monophonic       = "monophonic";        // bool (instrument)

    // Musical correction (also applied on re-detection)
    inline constexpr const char* quantize         = "quantize";          // choice: Off, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32
    inline constexpr const char* quantizeStrength = "quantizeStrength";  // 0..1
    inline constexpr const char* scaleKey         = "scaleKey";          // choice: C..B
    inline constexpr const char* scaleType        = "scaleType";         // choice: Off, Major, Minor, ... (hs::Scale)
    inline constexpr const char* autoScale        = "autoScale";         // bool: detect the key and correct notes to it
    inline constexpr const char* autoScaleStrength = "autoScaleStrength"; // choice: hs::CorrectionStrength
    inline constexpr const char* octave           = "octave";            // int -3..3

    // Tempo
    inline constexpr const char* tempoMode        = "tempoMode";         // choice: TempoMode
    inline constexpr const char* tempo            = "tempo";             // 40..240 BPM (Manual)

    // Monitoring / playback
    inline constexpr const char* monitor          = "monitor";           // bool: pass input audio to the output
    inline constexpr const char* playAudio        = "playAudio";         // bool: play the recording during playback
    inline constexpr const char* playNotes        = "playNotes";         // bool: play detected notes during playback
    inline constexpr const char* previewLevel     = "previewLevel";      // 0..1 level of the built-in note preview synth
    inline constexpr const char* instrument       = "instrument";        // choice: Instrument (engine/Instruments.h)
}

/** Quantize choice index -> grid. division == 0 means Off. */
struct QuantizeChoice { int division; bool triplet; };
QuantizeChoice quantizeChoiceFromIndex (int index);

juce::StringArray inputModeNames();
juce::StringArray importContentNames();
juce::StringArray correctionStrengthNames();
juce::StringArray quantizeNames();
juce::StringArray keyNames();
juce::StringArray scaleNames();
juce::StringArray instrumentNames();

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace humscribe
