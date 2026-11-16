// Generated from the SFZ map of FreePats "Upright Piano KW" (CC0), version 2022-02-21.
// Key ranges, root keys and loop points are the original ones; files were converted to mono Ogg Vorbis.
// tuneCents was measured by us (FFT of the first second: partial 1 from C3 up, partial 2 below) and
// brings each sample to equal temperament with a mild stretch (-0.4 cent/semitone below C3,
// +0.5 cent/semitone above C6); the recording itself has a flat bass (up to -90 cents at B0).
#pragma once

namespace humscribe::engine::instruments
{

struct PianoRegion
{
    int layer;          // 0 = soft (velocity 1..80), 1 = hard (81..127)
    int loKey, hiKey, rootKey;
    const char* resource;   // HumScribeData resource name
    int loopStart, loopEnd;  // sample frames, -1 = not looped
    float tuneCents;         // correction to equal temperament (A4 = 440 Hz) with a mild stretch
};

inline constexpr PianoRegion kPianoRegions[] =
{
    { 0,  21,  22,  21, "piano_021_L_ogg", 244730, 333808, 31.2f },
    { 0,  23,  25,  24, "piano_024_L_ogg", 325127, 471187, 27.0f },
    { 0,  26,  28,  27, "piano_027_L_ogg", 412198, 566248, 39.5f },
    { 0,  29,  31,  30, "piano_030_L_ogg", 335793, 486976, 37.6f },
    { 0,  32,  34,  33, "piano_033_L_ogg", 348550, 524031, 17.1f },
    { 0,  35,  37,  36, "piano_036_L_ogg", 397535, 510386, 26.5f },
    { 0,  38,  40,  39, "piano_039_L_ogg", 425067, 585179, 8.5f },
    { 0,  41,  43,  42, "piano_042_L_ogg", 327987, 438561, 11.6f },
    { 0,  44,  46,  45, "piano_045_L_ogg", 240292, 361157, 7.9f },
    { 0,  47,  49,  48, "piano_048_L_ogg", 137735, 212674, 6.9f },
    { 0,  50,  52,  51, "piano_051_L_ogg", 188513, 255624, 11.8f },
    { 0,  53,  55,  54, "piano_054_L_ogg", 134294, 213980, 12.7f },
    { 0,  56,  58,  57, "piano_057_L_ogg", 173690, 283676, 5.4f },
    { 0,  59,  61,  60, "piano_060_L_ogg", 199374, 354248, 3.8f },
    { 0,  62,  64,  63, "piano_063_L_ogg", 111422, 184757, 4.3f },
    { 0,  65,  67,  66, "piano_066_L_ogg", 151730, 255601, 0.3f },
    { 0,  68,  70,  69, "piano_069_L_ogg", -1, -1, -0.5f },
    { 0,  71,  73,  72, "piano_072_L_ogg", -1, -1, 8.3f },
    { 0,  74,  76,  75, "piano_075_L_ogg", -1, -1, -3.4f },
    { 0,  77,  79,  78, "piano_078_L_ogg", -1, -1, -2.1f },
    { 0,  80,  82,  81, "piano_081_L_ogg", -1, -1, -2.1f },
    { 0,  83,  85,  84, "piano_084_L_ogg", -1, -1, 3.5f },
    { 0,  86,  88,  87, "piano_087_L_ogg", -1, -1, 1.5f },
    { 0,  89,  91,  90, "piano_090_L_ogg", -1, -1, 10.8f },
    { 0,  92,  94,  93, "piano_093_L_ogg", -1, -1, 2.3f },
    { 0,  95,  97,  96, "piano_096_L_ogg", -1, -1, 7.7f },
    { 0,  98, 100,  99, "piano_099_L_ogg", -1, -1, -3.7f },
    { 0, 101, 103, 102, "piano_102_L_ogg", -1, -1, -14.5f },
    { 0, 104, 106, 105, "piano_105_L_ogg", -1, -1, -9.0f },
    { 0, 107, 108, 108, "piano_108_L_ogg", -1, -1, -18.5f },
    { 1,  21,  22,  21, "piano_021_H_ogg", 226952, 310216, 32.3f },
    { 1,  23,  23,  23, "piano_023_H_ogg", 238766, 332736, 80.4f },
    { 1,  24,  25,  24, "piano_024_H_ogg", 306378, 424657, 26.1f },
    { 1,  26,  28,  27, "piano_027_H_ogg", 345735, 461796, 39.3f },
    { 1,  29,  31,  30, "piano_030_H_ogg", 240705, 351556, 37.9f },
    { 1,  32,  33,  33, "piano_033_H_ogg", 332232, 442432, 15.9f },
    { 1,  34,  35,  35, "piano_035_H_ogg", 256475, 366932, 10.7f },
    { 1,  36,  37,  36, "piano_036_H_ogg", 256636, 376577, 26.1f },
    { 1,  38,  40,  39, "piano_039_H_ogg", 288169, 398441, 8.1f },
    { 1,  41,  45,  42, "piano_042_H_ogg", 250236, 393511, 11.0f },
    { 1,  46,  47,  47, "piano_047_H_ogg", 238940, 341297, 3.1f },
    { 1,  48,  49,  48, "piano_048_H_ogg", 196763, 307070, 5.8f },
    { 1,  50,  52,  51, "piano_051_H_ogg", 162986, 240314, 10.6f },
    { 1,  53,  55,  54, "piano_054_H_ogg", 194343, 265634, 13.3f },
    { 1,  56,  57,  57, "piano_057_H_ogg", 120679, 186801, 4.6f },
    { 1,  58,  61,  59, "piano_059_H_ogg", 163021, 227577, 6.5f },
    { 1,  62,  64,  63, "piano_063_H_ogg", 151896, 217597, 4.5f },
    { 1,  65,  67,  66, "piano_066_H_ogg", 138527, 185330, 0.6f },
    { 1,  68,  69,  69, "piano_069_H_ogg", -1, -1, -0.6f },
    { 1,  70,  71,  71, "piano_071_H_ogg", -1, -1, -1.6f },
    { 1,  72,  73,  72, "piano_072_H_ogg", -1, -1, -2.0f },
    { 1,  74,  76,  75, "piano_075_H_ogg", -1, -1, -0.9f },
    { 1,  77,  79,  78, "piano_078_H_ogg", -1, -1, -1.7f },
    { 1,  80,  81,  81, "piano_081_H_ogg", -1, -1, -1.9f },
    { 1,  82,  83,  83, "piano_083_H_ogg", -1, -1, -0.4f },
    { 1,  84,  85,  84, "piano_084_H_ogg", -1, -1, 3.8f },
    { 1,  86,  88,  87, "piano_087_H_ogg", -1, -1, 2.0f },
    { 1,  89,  91,  90, "piano_090_H_ogg", -1, -1, 8.9f },
    { 1,  92,  93,  93, "piano_093_H_ogg", -1, -1, 3.2f },
    { 1,  94,  95,  95, "piano_095_H_ogg", -1, -1, 7.5f },
    { 1,  96,  97,  96, "piano_096_H_ogg", -1, -1, 2.8f },
    { 1,  98, 100,  99, "piano_099_H_ogg", -1, -1, -9.4f },
    { 1, 101, 103, 102, "piano_102_H_ogg", -1, -1, -8.7f },
    { 1, 104, 105, 105, "piano_105_H_ogg", -1, -1, -11.8f },
    { 1, 106, 107, 107, "piano_107_H_ogg", -1, -1, -22.1f },
    { 1, 108, 108, 108, "piano_108_H_ogg", -1, -1, -22.4f },
};

inline constexpr int kPianoSampleRate = 44100;

} // namespace humscribe::engine::instruments
