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

/** One track of a multi-track file (for example one separated layer). */
struct MidiTrack
{
    std::string name;
    std::vector<Note> notes;
    int channel = 0;          // 0-based; 9 for General MIDI drums
    int program = -1;         // General MIDI program, or -1 for none
};

/** Builds a format-1 Standard MIDI File: a conductor track (tempo, 4/4) followed by one track per
    entry, each with its name, program and notes on its own channel. Muted notes are not written. */
std::vector<uint8_t> buildMultiTrackMidiFile (const std::vector<MidiTrack>& tracks, double bpm, int ppq = 480);

/** Writes bytes to a file. Path is UTF-8. */
bool writeBytesToFile (const std::string& pathUtf8, const std::vector<uint8_t>& bytes);

struct ParsedMidi
{
    int format = 0;
    int ppq = 480;
    double bpm = 120.0;
    int channel = 0;          // channel of the first note
    std::vector<Note> notes;  // seconds, using the file's (first) tempo
    std::vector<int> noteChannels;           // channel of each note, parallel to notes
    std::vector<std::string> trackNames;     // one entry per MTrk chunk (empty when unnamed)
};

/** Minimal SMF reader (formats 0 and 1, single tempo). Used by tests and the CLI. */
bool parseMidiFile (const uint8_t* data, size_t size, ParsedMidi& out);

} // namespace hs
