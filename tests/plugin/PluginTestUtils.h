// Shared helpers for the headless processor tests: a JUCE message loop that tests can pump,
// a rig that drives processBlock with arbitrary block sizes, and file helpers.
#pragma once

#include "hs_test.h"
#include "TestSignals.h"

#include "PluginProcessor.h"
#include "engine/TestHooks.h"

#include "hs/Engine.h"
#include "hs/MidiFile.h"
#include "hs/NoteOps.h"

#include <chrono>
#include <functional>
#include <memory>
#include <random>
#include <thread>
#include <vector>

// JUCE_MODAL_LOOPS_PERMITTED is 0 in this build, so MessageManager::runDispatchLoopUntil() does
// not exist. This internal JUCE function (juce_Messaging_windows.cpp) dispatches one message.
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }

namespace pt
{

inline juce::File outputDir()
{
    auto dir = juce::File (HS_TEST_OUTPUT_DIR).getChildFile ("plugin");
    dir.createDirectory();
    return dir;
}

/** One JUCE GUI environment for the whole test run; settings go to the test output folder. */
inline void initJuce()
{
    // Not a static ScopedJuceInitialiser_GUI: that would shut JUCE down during static destruction,
    // after JUCE's own later-created statics are gone (heap corruption on exit, QA-103). Instead JUCE
    // is shut down by main() after the last test, while everything still exists.
    // A heap-held scoped initialiser keeps JUCE's reference count above zero for the whole run, so
    // tests that make their own ScopedJuceInitialiser_GUI never shut it down part-way through.
    static const bool initialised = []
    {
        auto* holder = new juce::ScopedJuceInitialiser_GUI();
        hs_test::onFinished() = [holder] { delete holder; };
        return true;
    }();
    juce::ignoreUnused (initialised);

    static const bool configured = []
    {
        humscribe::testhooks::setUserSettingsDirectory (outputDir().getChildFile ("settings"));
        return true;
    }();
    (void) configured;
}

/** Runs the message loop (timers, async updates, change messages) for about `ms` milliseconds. */
inline void pump (int ms = 0)
{
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + ms;
    do
    {
        for (int i = 0; i < 1000 && juce::detail::dispatchNextMessageOnSystemQueue (true); ++i) {}
        if (ms > 0)
            juce::Thread::sleep (1);
    }
    while (juce::Time::getMillisecondCounterHiRes() < deadline);
}

template <typename Predicate>
inline bool pumpUntil (Predicate predicate, int timeoutMs)
{
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + timeoutMs;
    while (! predicate())
    {
        if (juce::Time::getMillisecondCounterHiRes() > deadline)
            return false;
        pump (5);
    }
    return true;
}

struct MidiEv
{
    juce::int64 pos = 0;   // absolute sample position since the rig started
    bool on = false;
    int channel = 1, pitch = 60, velocity = 0;
};

inline void setParam (humscribe::HumScribeProcessor& p, const char* id, float value)
{
    if (auto* param = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id)))
        param->setValueNotifyingHost (param->convertTo0to1 (value));
}

inline float getParam (humscribe::HumScribeProcessor& p, const char* id)
{
    return p.apvts.getRawParameterValue (id)->load();
}

/** Owns a processor and feeds it audio block by block, collecting outputs and MIDI. */
struct Rig
{
    std::unique_ptr<humscribe::HumScribeProcessor> p;
    double sampleRate = 48000.0;
    int channels = 2;
    juce::int64 position = 0;
    std::vector<MidiEv> midi;
    juce::AudioBuffer<float> buffer;
    juce::MidiBuffer midiBuffer;

    explicit Rig (double sr = 48000.0, int block = 512, int numChannels = 2)
    {
        initJuce();
        p = std::make_unique<humscribe::HumScribeProcessor>();
        configure (sr, block, numChannels);
    }

    ~Rig()
    {
        if (p != nullptr)
            p->releaseResources();
        p.reset();
        pump (0);
    }

    void configure (double sr, int block, int numChannels)
    {
        sampleRate = sr;
        channels = numChannels;
        const auto set = numChannels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (set);
        layout.outputBuses.add (set);
        HS_CHECK (p->setBusesLayout (layout));
        p->setRateAndBufferSizeDetails (sr, block);
        p->prepareToPlay (sr, block);
        buffer.setSize (numChannels, 16384, false, true, false);
        midiBuffer.ensureSize (8192);
    }

    /** Processes numSamples. input(channel, absoluteSample) gives the input (nullptr = silence);
        nextBlock() gives each block size. Output channels are appended to outL / outR. */
    void run (juce::int64 numSamples,
              const std::function<float (int, juce::int64)>& input,
              const std::function<int()>& nextBlock,
              std::vector<float>* outL = nullptr, std::vector<float>* outR = nullptr)
    {
        juce::int64 done = 0;
        while (done < numSamples)
        {
            const int n = (int) std::min<juce::int64> (std::max (1, nextBlock()), numSamples - done);
            processOne (n, input, outL, outR);
            done += n;
        }
    }

    void runFixed (juce::int64 numSamples, int block,
                   const std::function<float (int, juce::int64)>& input = nullptr,
                   std::vector<float>* outL = nullptr, std::vector<float>* outR = nullptr)
    {
        run (numSamples, input, [block] { return block; }, outL, outR);
    }

    void processOne (int n, const std::function<float (int, juce::int64)>& input,
                     std::vector<float>* outL = nullptr, std::vector<float>* outR = nullptr)
    {
        if (buffer.getNumSamples() < n)
            buffer.setSize (channels, n, false, true, false);

        juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), channels, n);
        for (int ch = 0; ch < channels; ++ch)
        {
            auto* d = block.getWritePointer (ch);
            for (int i = 0; i < n; ++i)
                d[i] = input ? input (ch, position + i) : 0.0f;
        }

        midiBuffer.clear();
        p->processBlock (block, midiBuffer);

        for (const auto meta : midiBuffer)
        {
            const auto m = meta.getMessage();
            if (m.isNoteOnOrOff())
                midi.push_back ({ position + meta.samplePosition, m.isNoteOn(), m.getChannel(), m.getNoteNumber(), (int) m.getVelocity() });
        }

        if (outL != nullptr) outL->insert (outL->end(), block.getReadPointer (0), block.getReadPointer (0) + n);
        if (outR != nullptr) outR->insert (outR->end(), block.getReadPointer (channels > 1 ? 1 : 0), block.getReadPointer (channels > 1 ? 1 : 0) + n);
        position += n;
    }
};

/** Counts notes left sounding: every note-on must be followed by a note-off of the same key. */
inline int countStuckNotes (const std::vector<MidiEv>& events)
{
    int open[17][128] = {};
    for (const auto& e : events)
    {
        auto& slot = open[juce::jlimit (0, 16, e.channel)][juce::jlimit (0, 127, e.pitch)];
        slot += e.on ? 1 : -1;
        if (slot < 0)
            slot = 0;   // stray offs are harmless
    }
    int stuck = 0;
    for (auto& ch : open)
        for (int v : ch)
            stuck += v;
    return stuck;
}

inline bool writeWav (const juce::File& file, const std::vector<std::vector<float>>& channelData, double sampleRate, int bits)
{
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    if (stream == nullptr)
        return false;

    const auto numChannels = (unsigned int) channelData.size();
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withNumChannels ((int) numChannels)
                             .withBitsPerSample (bits)
                             .withSampleFormat (bits == 32 ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                           : juce::AudioFormatWriterOptions::SampleFormat::integral);
    auto writer = wav.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    const int length = channelData.empty() ? 0 : (int) channelData[0].size();
    std::vector<const float*> pointers;
    for (const auto& c : channelData)
        pointers.push_back (c.data());
    if (length > 0)
        writer->writeFromFloatArrays (pointers.data(), (int) numChannels, length);
    return true;
}

inline std::vector<hs::Note> makeNotes (int count, double spacing, double length, int basePitch)
{
    std::vector<hs::Note> notes;
    for (int i = 0; i < count; ++i)
    {
        hs::Note n;
        n.start = 0.1 + i * spacing;
        n.end = n.start + length;
        n.pitch = basePitch + (i * 5) % 24;
        n.velocity = 0.3f + 0.04f * (float) (i % 16);
        notes.push_back (n);
    }
    return notes;
}

/** True when the voice engine in this build is the placeholder (no pitch track at all). */
inline bool voiceEngineIsPlaceholder()
{
    const auto audio = hs_test::synthHum ({ { 0.2, 0.8, 60 } }, 22050.0, 1.0);
    hs::Engine engine;
    const auto a = engine.analyze ({ audio.data(), audio.size(), 22050.0 }, hs::Mode::Voice);
    return a.voice.numFrames() == 0;
}

inline bool drumEngineIsPlaceholder()
{
    const auto audio = hs_test::synthDrums ({ { 0.2, hs_test::DrumKind::Kick }, { 0.6, hs_test::DrumKind::Snare } }, 22050.0, 1.0);
    hs::Engine engine;
    const auto a = engine.analyze ({ audio.data(), audio.size(), 22050.0 }, hs::Mode::Drums);
    return a.drums.hits.empty();
}

} // namespace pt
