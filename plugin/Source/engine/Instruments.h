// The preview instruments (what the detected notes sound like inside HumScribe).
// Shared by the parameter list, the preview synth, the UI and MIDI export.
#pragma once

namespace humscribe
{

enum class Instrument : int
{
    AcousticPiano = 0,   // realistic, sampled grand/upright piano
    Piano,               // light synthesized piano (the original preview tone)
    Guitar,              // plucked acoustic guitar
    Violin,              // bowed violin
    Flute,               // flute
    Harmonium,           // reed harmonium
    Count
};

constexpr int kNumInstruments = (int) Instrument::Count;

inline const char* instrumentName (Instrument i)
{
    switch (i)
    {
        case Instrument::AcousticPiano: return "Acoustic Piano";
        case Instrument::Piano:         return "Soft Piano";
        case Instrument::Guitar:        return "Guitar";
        case Instrument::Violin:        return "Violin";
        case Instrument::Flute:         return "Flute";
        case Instrument::Harmonium:     return "Harmonium";
        case Instrument::Count:         break;
    }
    return "Acoustic Piano";
}

/** General MIDI program (0-based) written into exported MIDI so a GM player picks a similar sound. */
inline int instrumentGmProgram (Instrument i)
{
    switch (i)
    {
        case Instrument::AcousticPiano: return 0;    // Acoustic Grand Piano
        case Instrument::Piano:         return 1;    // Bright Acoustic Piano
        case Instrument::Guitar:        return 24;   // Acoustic Guitar (nylon)
        case Instrument::Violin:        return 40;   // Violin
        case Instrument::Flute:         return 73;   // Flute
        case Instrument::Harmonium:     return 20;   // Reed Organ
        case Instrument::Count:         break;
    }
    return 0;
}

} // namespace humscribe
