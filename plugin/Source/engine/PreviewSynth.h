// Small built-in synth for previewing notes: a soft, neutral additive tone for pitched notes
// and simple synthesized drums for General MIDI percussion notes.
// Fixed voice count, no allocation after construction; audio thread only (prepare() excepted).
#pragma once

#include <array>
#include <cstdint>

namespace humscribe::engine
{

class PreviewSynth
{
public:
    static constexpr int kNumVoices = 24;

    void prepare (double sampleRate) noexcept;

    /** Silences everything immediately (use only when the output is not audible, e.g. prepare). */
    void reset() noexcept;

    /** autoReleaseSamples > 0 releases the note on its own after that many samples (audition). */
    void noteOn (int channel, int pitch, float velocity, bool drum, int autoReleaseSamples = -1) noexcept;
    void noteOff (int channel, int pitch) noexcept;

    /** Releases every sounding pitched note (drums finish their natural decay). */
    void allNotesOff() noexcept;

    /** Chooses the sound for pitched notes (humscribe::Instrument). Notes already sounding keep
        their instrument; new notes use the new one. Audio thread; no allocation. */
    void setInstrument (int instrumentIndex) noexcept;

    /** Adds numSamples of output to `out`. */
    void render (float* out, int numSamples) noexcept;

    int getNumActiveVoices() const noexcept;

private:
    enum class DrumType { None, Kick, Snare, Clap, ClosedHat, OpenHat, Tom, Cymbal, Perc };

    struct Voice
    {
        bool active = false;
        int channel = 0, pitch = 0;
        uint64_t age = 0;
        DrumType drum = DrumType::None;
        float gain = 0.0f;

        // pitched
        double phase = 0.0, phaseInc = 0.0;
        int stage = 0;               // 0 attack, 1 decay/sustain, 2 release
        float env = 0.0f;
        int autoRelease = -1;

        // drums
        float attack = 0.0f, attackInc = 1.0f;
        double freq = 0.0, freqEnd = 0.0, freqCoef = 1.0;
        float toneEnv = 0.0f, toneCoef = 0.0f, toneAmt = 0.0f;
        float noiseEnv = 0.0f, noiseCoef = 0.0f, noiseAmt = 0.0f;
        float hpCoef = 0.0f, lpState = 0.0f;
    };

    static DrumType drumTypeFor (int pitch) noexcept;
    float coefFor (double seconds) const noexcept;
    float nextNoise() noexcept;
    Voice& allocateVoice() noexcept;
    void startDrum (Voice& v, int pitch) noexcept;
    void renderPitched (Voice& v, float* out, int numSamples) noexcept;
    void renderDrum (Voice& v, float* out, int numSamples) noexcept;

    std::array<Voice, kNumVoices> voices {};
    double sampleRate = 44100.0;
    float attackStep = 0.0f, decayCoef = 0.0f, releaseCoef = 0.0f;
    uint32_t noiseState = 0x12345678u;
    uint64_t ageCounter = 0;
};

} // namespace humscribe::engine
