#include "Parameters.h"

#include "engine/Instruments.h"
#include "hs/NoteOps.h"

namespace humscribe
{

QuantizeChoice quantizeChoiceFromIndex (int index)
{
    switch (index)
    {
        case 1:  return { 4, false };
        case 2:  return { 8, false };
        case 3:  return { 8, true };
        case 4:  return { 16, false };
        case 5:  return { 16, true };
        case 6:  return { 32, false };
        default: return { 0, false };
    }
}

juce::StringArray inputModeNames()     { return { "Voice & Humming", "Drums", "Instrument", "Audio Import" }; }
juce::StringArray correctionStrengthNames()
{
    return { "Gentle (quick slips only)", "Smart (out-of-tune notes)", "Strong (every note into the key)" };
}

juce::StringArray importContentNames() { return { "Chords & melody (AI)", "Single melody", "Drums", "Full song: separate layers (AI)" }; }
juce::StringArray quantizeNames()      { return { "Off", "1/4", "1/8", "1/8 triplet", "1/16", "1/16 triplet", "1/32" }; }
juce::StringArray keyNames()           { return { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }; }

juce::StringArray scaleNames()
{
    juce::StringArray names;
    for (int i = 0; i < (int) hs::Scale::Count; ++i)
        names.add (hs::scaleName ((hs::Scale) i));
    return names;
}

juce::StringArray instrumentNames()
{
    juce::StringArray names;
    for (int i = 0; i < kNumInstruments; ++i)
        names.add (instrumentName ((Instrument) i));
    return names;
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto percent = AudioParameterFloatAttributes()
                       .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; })
                       .withValueFromStringFunction ([] (const String& s) { return s.retainCharacters ("0123456789.-").getFloatValue() / 100.0f; });

    auto milliseconds = AudioParameterFloatAttributes()
                            .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " ms"; })
                            .withValueFromStringFunction ([] (const String& s) { return s.retainCharacters ("0123456789.-").getFloatValue(); });

    auto bpm = AudioParameterFloatAttributes()
                   .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " BPM"; })
                   .withValueFromStringFunction ([] (const String& s) { return s.retainCharacters ("0123456789.-").getFloatValue(); });

    const NormalisableRange<float> unit (0.0f, 1.0f, 0.001f);

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::mode, 1 }, "Input mode", inputModeNames(), 0));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::importContent, 1 }, "Import content", importContentNames(), (int) ImportContent::Layers));

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::sensitivity, 1 }, "Sensitivity", unit, 0.5f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::minNoteMs, 1 }, "Shortest note",
                                                       NormalisableRange<float> (30.0f, 400.0f, 1.0f, 0.5f), 90.0f, milliseconds));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::smoothing, 1 }, "Pitch smoothing", unit, 0.5f, percent));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::splitRepeated, 1 }, "Split repeated notes", true));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::monophonic, 1 }, "One note at a time", false));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::quantize, 1 }, "Quantize", quantizeNames(), 0));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::quantizeStrength, 1 }, "Quantize strength", unit, 1.0f, percent));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::scaleKey, 1 }, "Key", keyNames(), 0));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::scaleType, 1 }, "Scale", scaleNames(), 0));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::autoScale, 1 }, "Auto scale correction", true));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::autoScaleStrength, 1 }, "Correction strength",
                                                        correctionStrengthNames(), 1));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { ParamID::octave, 1 }, "Octave shift", -3, 3, 0));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::tempoMode, 1 }, "Tempo", StringArray { "Auto", "Manual" }, 0));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::tempo, 1 }, "Manual tempo",
                                                       NormalisableRange<float> (40.0f, 240.0f, 0.1f), 120.0f, bpm));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::monitor, 1 }, "Monitor input", true));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::playAudio, 1 }, "Play recording", true));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamID::playNotes, 1 }, "Play notes", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamID::previewLevel, 1 }, "Note preview level", unit, 0.7f, percent));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamID::instrument, 1 }, "Note sound", instrumentNames(), 0));

    return layout;
}

} // namespace humscribe
