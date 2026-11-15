// Capture: sample-accurate takes at several rates / block sizes / layouts, auto-stop,
// too-short and silent takes, waveform peaks, metering, rate change during a take.
#include "PluginTestUtils.h"

using humscribe::SessionState;

namespace
{
    float testSignal (int channel, juce::int64 i, double sr)
    {
        const double t = (double) i / sr;
        return channel == 0 ? (float) (0.5 * std::sin (2.0 * 3.141592653589793 * 220.0 * t))
                            : (float) (0.3 * std::sin (2.0 * 3.141592653589793 * 331.0 * t + 0.4));
    }

    struct CaptureCase { double sr; int channels; int block; bool randomBlocks; };
}

HS_TEST (capture_is_sample_accurate_across_rates_and_block_sizes)
{
    const CaptureCase cases[] = {
        { 44100.0, 2, 64, false },
        { 48000.0, 1, 512, false },
        { 96000.0, 2, 1000, true },
        { 8000.0, 2, 8192, false },
        { 192000.0, 2, 37, false },
        { 22050.0, 1, 1, false },
    };

    for (const auto& tc : cases)
    {
        pt::Rig rig (tc.sr, tc.block, tc.channels);
        auto& p = *rig.p;
        pt::setParam (p, humscribe::ParamID::monitor, 0.0f);

        std::mt19937 rng (7);
        std::uniform_int_distribution<int> sizes (1, 2048);
        auto nextBlock = [&] { return tc.randomBlocks ? sizes (rng) : tc.block; };

        const auto total = (juce::int64) (0.75 * tc.sr) + 13;   // deliberately not a whole block count
        auto input = [&] (int ch, juce::int64 i) { return testSignal (ch, i, tc.sr); };

        p.startRecording();
        HS_CHECK (p.isRecording());
        HS_CHECK (p.getSessionState() == SessionState::Recording);
        rig.run (total, input, nextBlock);
        p.stopRecording();

        HS_CHECK (p.getSessionState() == SessionState::HasAudio);
        HS_CHECK (p.hasAudio());
        HS_CHECK (p.getAudioSourceName() == "Recording");
        HS_CHECK_NEAR (p.getAudioSampleRate(), tc.sr, 1e-9);
        HS_CHECK_NEAR (p.getAudioLengthSeconds() * tc.sr, (double) total, 1e-6);

        // One bin per sample: min == max == the exact mono mix.
        std::vector<float> mins, maxs;
        p.getWaveformPeaks (0.0, (double) total / tc.sr, (int) total, mins, maxs);
        HS_REQUIRE ((juce::int64) mins.size() == total);

        int mismatches = 0;
        for (juce::int64 i = 0; i < total; ++i)
        {
            const float expected = tc.channels == 1 ? input (0, i) : (0.0f + input (0, i) + input (1, i)) * 0.5f;
            if (mins[(size_t) i] != expected || maxs[(size_t) i] != expected)
                ++mismatches;
        }
        HS_CHECK_MSG (mismatches == 0, std::to_string (mismatches) + " samples differ at " + std::to_string (tc.sr) + " Hz");

        // Play the clip back (monitor off, no notes): the output is the clip, sample for sample.
        std::vector<float> outL, outR;
        p.startPlayback();
        rig.run (total + 4096, nullptr, nextBlock, &outL, &outR);

        int playbackMismatches = 0;
        for (juce::int64 i = 0; i < total; ++i)
        {
            const float expected = tc.channels == 1 ? input (0, i) : (0.0f + input (0, i) + input (1, i)) * 0.5f;
            if (outL[(size_t) i] != expected || outR[(size_t) i] != expected)
                ++playbackMismatches;
        }
        HS_CHECK_MSG (playbackMismatches == 0, std::to_string (playbackMismatches) + " playback samples differ");
        HS_CHECK (! p.isPlaying());   // stopped by itself at the end of the clip
    }
}

HS_TEST (capture_auto_stops_at_the_limit)
{
    pt::Rig rig (48000.0, 480, 2);
    auto& p = *rig.p;
    humscribe::testhooks::setMaxRecordSecondsOverride (0.5);

    p.startRecording();
    rig.runFixed (48000, 480, [] (int, juce::int64 i) { return 0.25f * (float) std::sin (0.01 * (double) i); });

    HS_CHECK (pt::pumpUntil ([&] { return ! p.isRecording(); }, 2000));
    humscribe::testhooks::setMaxRecordSecondsOverride (0.0);

    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK_NEAR (p.getAudioLengthSeconds(), 0.5, 1e-9);
    const auto status = p.getStatusMessage();
    HS_CHECK (status.text.containsIgnoreCase ("limit"));
    HS_CHECK (! status.isError);
    std::printf ("    status: %s\n", status.text.toRawUTF8());
}

HS_TEST (capture_too_short_take_leaves_session_empty)
{
    pt::Rig rig (44100.0, 256, 2);
    auto& p = *rig.p;
    const int serialBefore = p.getStatusMessage().serial;

    p.startRecording();
    rig.runFixed (4410, 256, [] (int, juce::int64) { return 0.2f; });   // 0.1 s
    p.stopRecording();

    HS_CHECK (p.getSessionState() == SessionState::Empty);
    HS_CHECK (! p.hasAudio());
    const auto status = p.getStatusMessage();
    HS_CHECK (status.isError);
    HS_CHECK (status.text.containsIgnoreCase ("short"));
    HS_CHECK (status.serial > serialBefore);

    // Stop without any processBlock at all.
    p.startRecording();
    p.stopRecording();
    HS_CHECK (p.getSessionState() == SessionState::Empty);
    HS_CHECK (p.getStatusMessage().isError);
}

HS_TEST (capture_silent_take_is_kept_with_a_warning)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;

    p.startRecording();
    rig.runFixed (48000, 512);
    p.stopRecording();

    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK (! p.hasInputSignal());
    HS_CHECK (p.getStatusMessage().isError);
    HS_CHECK (p.getStatusMessage().text.containsIgnoreCase ("silent"));

    // Analysing silence explains instead of producing an empty result.
    HS_CHECK (! p.startAnalysis());
    HS_CHECK (p.getStatusMessage().text.containsIgnoreCase ("silent"));
}

HS_TEST (capture_metering_level_clip_and_signal_flags)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;

    HS_CHECK (! p.hasInputSignal());
    rig.runFixed (4800, 512, [] (int, juce::int64 i) { return 0.5f * (float) std::sin (0.05 * (double) i); });
    HS_CHECK (p.hasInputSignal());
    HS_CHECK_NEAR (p.getInputLevel(), 0.5, 0.01);
    HS_CHECK (! p.consumeInputClipFlag());

    rig.runFixed (512, 512, [] (int, juce::int64) { return 1.2f; });
    HS_CHECK (p.getInputLevel() > 1.0f);
    HS_CHECK (p.consumeInputClipFlag());
    HS_CHECK (! p.consumeInputClipFlag());   // reset by the call

    // Smooth decay: lower after silence, but not instantly zero.
    rig.runFixed (2400, 512);
    const float afterShort = p.getInputLevel();
    HS_CHECK (afterShort < 1.2f && afterShort > 0.1f);
    rig.runFixed (96000, 512);
    HS_CHECK (p.getInputLevel() < 0.01f);

    // NaN / Inf input neither poisons the meter nor the take.
    p.startRecording();
    rig.runFixed (24000, 500, [] (int ch, juce::int64 i)
    {
        if (i % 97 == 0) return std::numeric_limits<float>::quiet_NaN();
        if (i % 101 == 0) return std::numeric_limits<float>::infinity();
        return ch == 0 ? 0.1f : -0.1f;
    });
    p.stopRecording();
    HS_CHECK (std::isfinite (p.getInputLevel()));
    std::vector<float> mins, maxs;
    p.getWaveformPeaks (0.0, p.getAudioLengthSeconds(), 64, mins, maxs);
    bool finite = true;
    for (size_t i = 0; i < mins.size(); ++i)
        finite = finite && std::isfinite (mins[i]) && std::isfinite (maxs[i]);
    HS_CHECK (finite);
}

HS_TEST (capture_waveform_peaks_coarse_live_and_hostile_arguments)
{
    pt::Rig rig (48000.0, 512, 1);
    auto& p = *rig.p;

    // First second at amplitude 0.2, second second at 0.8.
    auto input = [] (int, juce::int64 i)
    {
        const float amp = i < 48000 ? 0.2f : 0.8f;
        return amp * (float) std::sin (2.0 * 3.141592653589793 * 100.0 * (double) i / 48000.0);
    };

    p.startRecording();
    rig.runFixed (48000, 512, input);

    // Peaks are available while still recording (drained by the background thread).
    HS_CHECK (pt::pumpUntil ([&] { return p.getAudioLengthSeconds() >= 0.99; }, 2000));
    std::vector<float> mins, maxs;
    p.getWaveformPeaks (0.0, 1.0, 10, mins, maxs);
    HS_CHECK (mins.size() == 10 && maxs.size() == 10);
    HS_CHECK_NEAR (maxs[5], 0.2, 0.01);
    HS_CHECK_NEAR (mins[5], -0.2, 0.01);

    rig.runFixed (48000, 512, input, nullptr, nullptr);
    p.stopRecording();

    p.getWaveformPeaks (0.0, 2.0, 4, mins, maxs);
    HS_CHECK_NEAR (maxs[0], 0.2, 0.01);
    HS_CHECK_NEAR (maxs[3], 0.8, 0.01);
    HS_CHECK_NEAR (mins[3], -0.8, 0.01);

    // Beyond the end: zeros. Hostile arguments: empty or zero vectors, never a crash.
    p.getWaveformPeaks (5.0, 6.0, 8, mins, maxs);
    HS_CHECK (mins.size() == 8 && maxs[7] == 0.0f && mins[0] == 0.0f);
    p.getWaveformPeaks (0.0, 1.0, 0, mins, maxs);
    HS_CHECK (mins.empty() && maxs.empty());
    p.getWaveformPeaks (1.0, 0.5, 3, mins, maxs);
    HS_CHECK (mins.size() == 3 && maxs[1] == 0.0f);
    p.getWaveformPeaks (std::numeric_limits<double>::quiet_NaN(), 1.0, 5, mins, maxs);
    HS_CHECK (maxs.size() == 5 && maxs[0] == 0.0f);
    p.getWaveformPeaks (0.0, 2.0, -4, mins, maxs);
    HS_CHECK (mins.empty());
}

HS_TEST (capture_sample_rate_change_mid_take_keeps_clip_rate)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;
    pt::setParam (p, humscribe::ParamID::monitor, 0.0f);

    p.startRecording();
    rig.runFixed (48000, 512, [] (int, juce::int64) { return 0.25f; });
    rig.configure (96000.0, 512, 2);    // host switches rate: the take ends where it was
    rig.runFixed (9600, 512, [] (int, juce::int64) { return 0.25f; });

    HS_CHECK (pt::pumpUntil ([&] { return ! p.isRecording(); }, 2000));
    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK_NEAR (p.getAudioSampleRate(), 48000.0, 1e-9);
    HS_CHECK_NEAR (p.getAudioLengthSeconds(), 1.0, 1e-9);
    std::printf ("    status: %s\n", p.getStatusMessage().text.toRawUTF8());

    // Played at 96 kHz the 1 s clip still lasts 1 s (resampled), at the same level.
    std::vector<float> out;
    p.startPlayback();
    rig.runFixed (2 * 96000 + 1024, 512, nullptr, &out);
    int nonZero = 0;
    for (float v : out)
        nonZero += std::abs (v) > 0.1f ? 1 : 0;
    HS_CHECK_NEAR (nonZero, 96000, 8);
    HS_CHECK_NEAR (out[48000], 0.25, 1e-4);
}

HS_TEST (capture_works_before_prepare_and_after_repeated_prepare)
{
    pt::initJuce();
    humscribe::HumScribeProcessor p;

    // processBlock before any prepareToPlay or UI.
    juce::AudioBuffer<float> buffer (2, 300);
    juce::MidiBuffer midi;
    buffer.clear();
    p.processBlock (buffer, midi);

    for (int i = 0; i < 5; ++i)
    {
        p.prepareToPlay (i % 2 == 0 ? 44100.0 : 96000.0, 64 << i);
        buffer.setSize (2, 64 << i);
        buffer.clear();
        p.processBlock (buffer, midi);
    }
    p.releaseResources();
    p.releaseResources();
    p.prepareToPlay (48000.0, 128);
    buffer.setSize (2, 0);
    p.processBlock (buffer, midi);   // zero-length block
    HS_CHECK (p.getSessionState() == SessionState::Empty);
}
