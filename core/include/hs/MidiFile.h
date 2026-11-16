// HumScribe engine - Standard MIDI File writing (and a small reader for verification).
#pragma once

#include "Types.h"

namespace hs
{

struct MidiWriteOptions
{
    double bpm = 120.0;
    int ppq = 480;            // ticks per quarter note
    int channel = 0;          // 0-based; use 9 for General MIDI drums
    std::string trackName = "HumScribe";
    int program = -1;         // General MIDI program (0..127) written at the start, or -1 for none
};

/** Builds a format-0 Standard MIDI File (tempo + track name + optional program + notes).
    Muted notes are not written. */
std::vector<uint8_t> buildMidiFile (const std::vector<Note>& notes, const MidiWriteOptions& options);

/** Writes the file to disk. Path is UTF-8. */
bool writeMidiFile (const std::string& pathUtf8, const std::vector<Note>& notes, const MidiWriteOptions& options);

struct ParsedMidi
{
    int format = 0;
    int ppq = 480;
    double bpm = 120.0;
    int channel = 0;          // channel of the first note
    std::vector<Note> notes;  // seconds, using the file's (first) tempo
};

/** Minimal SMF reader (formats 0 and 1, single tempo). Used by tests and the CLI. */
bool parseMidiFile (const uint8_t* data, size_t size, ParsedMidi& out);

} // namespace hs
