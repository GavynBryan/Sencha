// The mixer turns voices into samples with no device, so every promise it makes is
// checked on the numbers: level, side, speed, seams, fades and the ceiling.

#include "../../engine/src/audio/mix/AudioMixer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace
{
    constexpr std::uint32_t kRate = AudioMixer::kSampleRate;
    constexpr std::size_t kDelay = PeakLimiter::kDelayFrames;

    AudioClip Tone(float hertz, std::size_t frames, float level, std::uint32_t rate = kRate)
    {
        AudioClip clip{ .Samples = {}, .SampleRate = rate, .ChannelCount = 1 };
        for (std::size_t frame = 0; frame < frames; ++frame)
        {
            const double turn = 2.0 * std::numbers::pi * hertz * static_cast<double>(frame) / rate;
            clip.Samples.push_back(static_cast<std::int16_t>(std::lround(std::sin(turn) * level * 32767.0)));
        }
        return clip;
    }

    AudioClip Constant(std::size_t frames, float level, std::uint8_t channels = 1)
    {
        return { .Samples = std::vector<std::int16_t>(frames * channels, static_cast<std::int16_t>(level * 32768.0f)),
                 .SampleRate = kRate,
                 .ChannelCount = channels };
    }

    SoundClips Once(const AudioClip& clip) { return { .Body = &clip }; }
    SoundClips Looped(const AudioClip& clip) { return { .Body = &clip, .Looping = true }; }

    AudioClip Part(const AudioClip& whole, std::size_t from, std::size_t to)
    {
        AudioClip part = whole;
        part.Samples.assign(whole.Samples.begin() + static_cast<std::ptrdiff_t>(from),
                            whole.Samples.begin() + static_cast<std::ptrdiff_t>(to));
        return part;
    }

    std::vector<float> RenderFrames(AudioMixer& mixer, std::size_t frames)
    {
        std::vector<float> stereo(frames * 2);
        mixer.Render(stereo);
        return stereo;
    }

    // What a listener gets on one side once the limiter's delay has passed.
    std::vector<float> Side(const std::vector<float>& stereo, std::size_t side)
    {
        std::vector<float> samples;
        for (std::size_t at = kDelay * 2 + side; at < stereo.size(); at += 2)
            samples.push_back(stereo[at]);
        return samples;
    }

    float Loudness(const std::vector<float>& samples)
    {
        double sum = 0.0;
        for (const float sample : samples)
            sum += static_cast<double>(sample) * sample;
        return static_cast<float>(std::sqrt(sum / static_cast<double>(samples.size())));
    }

    float LargestStep(const std::vector<float>& samples)
    {
        float largest = 0.0f;
        for (std::size_t at = 1; at < samples.size(); ++at)
            largest = std::max(largest, std::abs(samples[at] - samples[at - 1]));
        return largest;
    }
}

TEST(AudioMixer, NothingPlayingIsSilence)
{
    AudioMixer mixer(4);
    EXPECT_EQ(Loudness(RenderFrames(mixer, 256)), 0.0f);
}

TEST(AudioMixer, PanMovesASoundAcrossWithoutChangingHowLoudItIs)
{
    const AudioClip clip = Tone(440.0f, kRate, 0.5f);
    for (const float pan : { -1.0f, -0.4f, 0.0f, 0.7f, 1.0f })
    {
        AudioMixer mixer(1);
        ASSERT_TRUE(mixer.Start(0, Once(clip), { .Pan = pan }));
        const std::vector<float> mix = RenderFrames(mixer, 4800);
        const float left = Loudness(Side(mix, 0));
        const float right = Loudness(Side(mix, 1));
        EXPECT_NEAR(std::hypot(left, right), 0.5f / std::numbers::sqrt2_v<float>, 0.005f) << pan;
        EXPECT_EQ(pan < 0.0f, left > right + 1e-4f) << pan;
        EXPECT_EQ(pan > 0.0f, right > left + 1e-4f) << pan;
    }
}

TEST(AudioMixer, AStereoClipInTheMiddleComesOutAsItIs)
{
    AudioMixer mixer(1);
    const AudioClip clip = Constant(kRate, 0.25f, 2);
    ASSERT_TRUE(mixer.Start(0, Once(clip), {}));
    const std::vector<float> mix = RenderFrames(mixer, 512);
    EXPECT_NEAR(Side(mix, 0).back(), 0.25f, 1e-4f);
    EXPECT_NEAR(Side(mix, 1).back(), 0.25f, 1e-4f);
}

TEST(AudioMixer, AClipOfAnotherRateLastsAsLongAndPitchShortensIt)
{
    const AudioClip second = Tone(440.0f, 44100, 0.5f, 44100);
    const auto framesUntilDone = [&](float pitch) {
        AudioMixer mixer(1);
        EXPECT_TRUE(mixer.Start(0, Once(second), { .Pitch = pitch }));
        std::uint32_t frames = 0;
        for (; mixer.IsSounding(0) && frames < 3 * kRate; frames += 48)
            (void)RenderFrames(mixer, 48);
        return frames;
    };
    EXPECT_NEAR(framesUntilDone(1.0f), kRate, 96);
    EXPECT_NEAR(framesUntilDone(2.0f), kRate / 2, 96);
    EXPECT_NEAR(framesUntilDone(20.0f), kRate / 8, 96) << "eight times is the most";
}

TEST(AudioMixer, ASoundAtPitchZeroStandsStillUntilStopped)
{
    AudioMixer mixer(1);
    const AudioClip clip = Tone(440.0f, 100, 0.5f);
    ASSERT_TRUE(mixer.Start(0, Once(clip), { .Pitch = 0.0f }));
    (void)RenderFrames(mixer, kRate);
    EXPECT_TRUE(mixer.IsSounding(0));
    mixer.Stop(0);
    (void)RenderFrames(mixer, 480);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, ALoopHasNoSeam)
{
    // A whole number of waves, so any step larger than the wave's own is the seam.
    const AudioClip clip = Tone(480.0f, 1000, 0.5f);
    for (const float pitch : { 1.0f, 0.77f, 1.31f })
    {
        AudioMixer mixer(1);
        ASSERT_TRUE(mixer.Start(0, Looped(clip), { .Pan = -1.0f, .Pitch = pitch }));
        const float steepest = 0.5f * 2.0f * std::numbers::pi_v<float> * 480.0f * pitch / kRate;
        EXPECT_LT(LargestStep(Side(RenderFrames(mixer, 12000), 0)), steepest * 1.05f) << pitch;
        EXPECT_TRUE(mixer.IsSounding(0));
    }
}

TEST(AudioMixer, StoppingPausingAndTurningDownNeverClick)
{
    const AudioClip clip = Constant(kRate, 0.5f);
    const auto largestStepAcross = [&](auto&& change) {
        AudioMixer mixer(1);
        EXPECT_TRUE(mixer.Start(0, Looped(clip), { .Pan = -1.0f }));
        std::vector<float> mix = RenderFrames(mixer, 1000);
        change(mixer);
        const std::vector<float> after = RenderFrames(mixer, 1000);
        mix.insert(mix.end(), after.begin(), after.end());
        return LargestStep(Side(mix, 0));
    };
    EXPECT_LT(largestStepAcross([](AudioMixer& mixer) { mixer.Stop(0); }), 0.003f);
    EXPECT_LT(largestStepAcross([](AudioMixer& mixer) { mixer.SetPaused(0, true); }), 0.003f);
    EXPECT_LT(largestStepAcross([](AudioMixer& mixer) { mixer.Set(0, { .Gain = 0.0f, .Pan = -1.0f }); }), 0.003f);
    EXPECT_LT(largestStepAcross([](AudioMixer& mixer) { mixer.Set(0, { .Pan = -1.0f, .LowPassHz = 300.0f }); }), 0.003f);
}

TEST(AudioMixer, AStoppedVoiceIsFreeWithinItsFadeAndAPausedOneIsNot)
{
    AudioMixer mixer(1);
    const AudioClip clip = Tone(440.0f, 2400, 0.5f);
    ASSERT_TRUE(mixer.Start(0, Once(clip), {}));
    (void)RenderFrames(mixer, 1000);
    mixer.SetPaused(0, true);
    (void)RenderFrames(mixer, 10 * kRate);
    ASSERT_TRUE(mixer.IsSounding(0)) << "a paused sound has not ended";
    mixer.SetPaused(0, false);
    (void)RenderFrames(mixer, 1000);
    EXPECT_TRUE(mixer.IsSounding(0)) << "no time passed for it while paused";
    EXPECT_FALSE(mixer.Start(0, Once(clip), {})) << "the voice is taken";

    mixer.Stop(0);
    (void)RenderFrames(mixer, kRate / 100);
    EXPECT_FALSE(mixer.IsSounding(0));
    EXPECT_TRUE(mixer.Start(0, Once(clip), {}));
}

TEST(AudioMixer, APausedSoundGoesOnWhereItLeftOff)
{
    // Climbs steadily, so its level says how far in it is.
    AudioClip climbing{ .Samples = {}, .SampleRate = kRate, .ChannelCount = 1 };
    for (int frame = 0; frame < 10000; ++frame)
        climbing.Samples.push_back(static_cast<std::int16_t>(frame));
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, Once(climbing), { .Pan = -1.0f }));
    (void)RenderFrames(mixer, 5000);
    mixer.SetPaused(0, true);
    (void)RenderFrames(mixer, kRate);
    mixer.SetPaused(0, false);
    // 5000 before, 240 fading out, then 1000 more less the limiter's delay.
    EXPECT_NEAR(RenderFrames(mixer, 1000)[1998] * 32768.0f, 6240.0f - kDelay - 1.0f, 2.0f);
}

TEST(AudioMixer, SettingsThatAreNotNumbersDoNotSpoilTheMix)
{
    constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
    constexpr float kEndless = std::numeric_limits<float>::infinity();
    const AudioClip clip = Tone(440.0f, 4800, 0.5f);
    AudioMixer mixer(2);
    ASSERT_TRUE(mixer.Start(0, Looped(clip), { .LowPassHz = 500.0f }));
    ASSERT_TRUE(mixer.Start(1, Looped(clip), {}));
    mixer.Set(0, { .Gain = kNone, .Pan = kNone, .Pitch = kNone, .LowPassHz = kNone });
    (void)RenderFrames(mixer, 1000);
    mixer.Set(0, { .Gain = kEndless, .Pan = kEndless, .Pitch = kEndless, .LowPassHz = kEndless });
    const std::vector<float> mix = RenderFrames(mixer, 4800);
    EXPECT_TRUE(std::ranges::all_of(mix, [](float sample) { return std::isfinite(sample); }));
    EXPECT_GT(Loudness(mix), 0.1f) << "the other sound still plays";
}

TEST(AudioMixer, AVoiceItDoesNotHaveIsRefused)
{
    const AudioClip threeChannels = Constant(100, 0.5f, 3);
    AudioMixer mixer(1);
    const AudioClip clip = Constant(100, 0.5f);
    EXPECT_FALSE(mixer.Start(1, Once(clip), {}));
    EXPECT_FALSE(mixer.Start(0, Once(threeChannels), {}));
    mixer.Set(1, {});
    mixer.Stop(1);
    EXPECT_FALSE(mixer.IsSounding(1));
}

TEST(AudioMixer, AVoiceStoppedWhilePausedIsFreed)
{
    AudioMixer mixer(1);
    const AudioClip clip = Constant(kRate, 0.5f);
    ASSERT_TRUE(mixer.Start(0, Looped(clip), {}));
    mixer.SetPaused(0, true);
    (void)RenderFrames(mixer, 1000);
    mixer.Stop(0);
    (void)RenderFrames(mixer, 1);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, ALowPassDullsHighSoundAndKeepsLow)
{
    const auto loudnessOf = [](float hertz, float cutoff) {
        AudioMixer mixer(1);
        const AudioClip clip = Tone(hertz, kRate, 0.5f);
        EXPECT_TRUE(mixer.Start(0, Looped(clip), { .LowPassHz = cutoff }));
        return Loudness(Side(RenderFrames(mixer, kRate), 0));
    };
    EXPECT_NEAR(loudnessOf(100.0f, 1000.0f) / loudnessOf(100.0f, kUnfilteredHz), 1.0f, 0.02f);
    // Three octaves over at 12 dB an octave is 1/64; at 48 kHz this filter's curve is a
    // little steeper up there, tan(pi * 1000 / rate)^2 / tan(pi * 8000 / rate)^2.
    EXPECT_NEAR(loudnessOf(8000.0f, 1000.0f) / loudnessOf(8000.0f, kUnfilteredHz), 0.0129f, 0.0005f);
}

TEST(AudioMixer, EveryVoiceAtFullStaysUnderTheCeiling)
{
    AudioMixer mixer(64);
    const AudioClip clip = Tone(220.0f, kRate, 1.0f);
    for (std::uint32_t voice = 0; voice < 64; ++voice)
        ASSERT_TRUE(mixer.Start(voice, Looped(clip), {}));
    const std::vector<float> mix = RenderFrames(mixer, kRate / 2);
    for (const float sample : mix)
        ASSERT_LE(std::abs(sample), PeakLimiter::kCeiling);
    EXPECT_GT(Loudness(mix), 0.3f) << "turned down, not off";
}

TEST(PeakLimiter, OnePeakIsTurnedDownAndWhatFollowsRecoversExactly)
{
    PeakLimiter limiter(static_cast<float>(kRate));
    std::vector<float> stereo(2 * kRate, 0.5f);
    stereo[2000] = 5.0f;
    stereo[2001] = -5.0f;
    limiter.Process(stereo);
    const std::size_t peak = 2000 + kDelay * 2;
    EXPECT_EQ(stereo[peak - 2 * kDelay - 2], 0.5f) << "untouched until the peak comes into view";
    EXPECT_NEAR(stereo[peak], PeakLimiter::kCeiling, 1e-3f);
    EXPECT_NEAR(stereo[peak + 1], -PeakLimiter::kCeiling, 1e-3f);
    EXPECT_LT(stereo[peak + 2], 0.2f) << "it comes back slowly";
    EXPECT_EQ(stereo.back(), 0.5f);
    for (const float sample : stereo)
        ASSERT_LE(std::abs(sample), PeakLimiter::kCeiling);
}

TEST(AudioMixer, AnAbsurdGainIsHeldAndStaysFinite)
{
    AudioMixer mixer(2);
    const AudioClip clip = Tone(440.0f, 4800, 1.0f);
    for (std::uint32_t voice = 0; voice < 2; ++voice)
        ASSERT_TRUE(mixer.Start(voice, Looped(clip), { .Gain = std::numeric_limits<float>::max() }));
    for (const float sample : RenderFrames(mixer, 4800))
        ASSERT_LE(std::abs(sample), PeakLimiter::kCeiling);
}

TEST(AudioMixer, EachSideOfAStereoClipIsDulledByItself)
{
    const AudioClip high = Tone(8000.0f, kRate, 0.5f);
    const AudioClip low = Tone(100.0f, kRate, 0.5f);
    AudioClip both{ .Samples = {}, .SampleRate = kRate, .ChannelCount = 2 };
    for (std::size_t frame = 0; frame < kRate; ++frame)
        both.Samples.insert(both.Samples.end(), { high.Samples[frame], low.Samples[frame] });
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, Looped(both), { .LowPassHz = 1000.0f }));
    const std::vector<float> mix = RenderFrames(mixer, kRate);
    EXPECT_LT(Loudness(Side(mix, 0)), 0.01f);
    EXPECT_GT(Loudness(Side(mix, 1)), 0.3f);
}

TEST(AudioMixer, RenderingNothingChangesNothing)
{
    AudioMixer mixer(1);
    const AudioClip clip = Constant(100, 0.5f);
    ASSERT_TRUE(mixer.Start(0, Once(clip), {}));
    mixer.Render({});
    EXPECT_TRUE(mixer.IsSounding(0));
}

TEST(AudioMixer, HowTheDeviceCutsTheStreamUpChangesNothing)
{
    const AudioClip tone = Tone(440.0f, 3000, 0.9f, 44100);
    const auto renderIn = [&](std::size_t block) {
        AudioMixer mixer(2);
        EXPECT_TRUE(mixer.Start(0, Looped(tone), { .Pitch = 1.3f }));
        EXPECT_TRUE(mixer.Start(1, Once(tone), { .Pan = 0.5f }));
        std::vector<float> mix;
        for (std::size_t done = 0; done < 9600; done += block)
        {
            if (done == 4800)
                mixer.Set(0, { .Gain = 0.4f, .Pan = -0.8f, .LowPassHz = 700.0f });
            const std::vector<float> part = RenderFrames(mixer, block);
            mix.insert(mix.end(), part.begin(), part.end());
        }
        return mix;
    };
    EXPECT_EQ(renderIn(4800), renderIn(32));
}

TEST(AudioMixer, ASilentVoiceComesBackWhereItWouldHaveBeen)
{
    AudioClip climbing{ .Samples = {}, .SampleRate = 44100, .ChannelCount = 1 };
    for (int frame = 0; frame < 5000; ++frame)
        climbing.Samples.push_back(static_cast<std::int16_t>(frame * 6));

    // The silent stretch is longer than the clip, so a loop wraps while nobody hears it.
    const auto lastSample = [&](float gainAtStart, float gainInTheMiddle) {
        AudioMixer mixer(1);
        EXPECT_TRUE(mixer.Start(0, Looped(climbing), { .Gain = gainAtStart, .Pan = -1.0f, .Pitch = 1.1f }));
        (void)RenderFrames(mixer, 2000);
        mixer.Set(0, { .Gain = gainInTheMiddle, .Pan = -1.0f, .Pitch = 1.1f });
        const std::vector<float> middle = RenderFrames(mixer, 8000);
        EXPECT_EQ(middle[middle.size() - 2] == 0.0f, gainInTheMiddle == 0.0f);
        mixer.Set(0, { .Pan = -1.0f, .Pitch = 1.1f });
        const std::vector<float> after = RenderFrames(mixer, 2000);
        return after[after.size() - 2];
    };
    const float alwaysHeard = lastSample(1.0f, 1.0f);
    EXPECT_NEAR(lastSample(1.0f, 0.0f), alwaysHeard, 1e-3f) << "silenced for a while";
    EXPECT_NEAR(lastSample(0.0f, 0.0f), alwaysHeard, 1e-3f) << "silent from the start";
}

TEST(AudioMixer, AVoicePausedWhileSilentKeepsItsPlace)
{
    AudioClip climbing{ .Samples = {}, .SampleRate = kRate, .ChannelCount = 1 };
    for (int frame = 0; frame < 20000; ++frame)
        climbing.Samples.push_back(static_cast<std::int16_t>(frame));

    const auto lastSample = [&](std::size_t framesPaused) {
        AudioMixer mixer(1);
        EXPECT_TRUE(mixer.Start(0, Once(climbing), { .Gain = 0.0f, .Pan = -1.0f }));
        (void)RenderFrames(mixer, 2000);
        mixer.SetPaused(0, true);
        (void)RenderFrames(mixer, framesPaused);
        mixer.SetPaused(0, false);
        mixer.Set(0, { .Pan = -1.0f });
        const std::vector<float> after = RenderFrames(mixer, 2000);
        return after[after.size() - 2];
    };
    EXPECT_NEAR(lastSample(8000), lastSample(1), 1e-4f);
}

TEST(AudioMixer, ASilentVoiceStillEndsStopsAndPausesOnTime)
{
    AudioMixer mixer(3);
    const AudioClip clip = Constant(1000, 0.5f);
    for (std::uint32_t voice = 0; voice < 3; ++voice)
        ASSERT_TRUE(mixer.Start(voice, Once(clip), { .Gain = 0.0f }));
    mixer.Stop(1);
    mixer.SetPaused(2, true);
    (void)RenderFrames(mixer, 999);
    EXPECT_TRUE(mixer.IsSounding(0));
    EXPECT_FALSE(mixer.IsSounding(1));
    (void)RenderFrames(mixer, 1);
    EXPECT_FALSE(mixer.IsSounding(0)) << "it ends when it would have ended aloud";
    EXPECT_TRUE(mixer.IsSounding(2)) << "a paused sound waits";
}

TEST(AudioMixer, ARecordingCutInThreePlaysAsTheWhole)
{
    const AudioClip whole = Tone(440.0f, 6000, 0.5f, 44100);
    const AudioClip start = Part(whole, 0, 1000);
    const AudioClip body = Part(whole, 1000, 3500);
    const AudioClip end = Part(whole, 3500, 6000);
    const auto render = [](const SoundClips& clips) {
        AudioMixer mixer(1);
        EXPECT_TRUE(mixer.Start(0, clips, { .Pitch = 1.1f }));
        return RenderFrames(mixer, 8000);
    };
    EXPECT_EQ(render({ .Start = &start, .Body = &body, .End = &end }), render(Once(whole)));
}

TEST(AudioMixer, AStartRunsIntoItsLoopAndIsNotHeardAgain)
{
    const AudioClip whole = Tone(480.0f, 4800, 0.5f);
    const AudioClip start = Part(whole, 0, 1050);
    const AudioClip body = Part(whole, 1050, 1150); // one whole turn, from the middle of one
    AudioMixer mixer(2);
    ASSERT_TRUE(mixer.Start(0, { .Start = &start, .Body = &body, .Looping = true }, { .Pitch = 0.9f }));
    const std::vector<float> looped = RenderFrames(mixer, 4800);
    AudioMixer reference(1);
    ASSERT_TRUE(reference.Start(0, Once(whole), { .Pitch = 0.9f }));
    const std::vector<float> expected = RenderFrames(reference, 4800);
    for (std::size_t at = 0; at < looped.size(); ++at)
        ASSERT_NEAR(looped[at], expected[at], 1e-3f) << "sample " << at;
}

TEST(AudioMixer, ALoopBegunPartWayThroughComesInWithoutAClickAndGoesRoundWhole)
{
    const AudioClip tone = Tone(440.0f, kRate / 10, 0.5f); // 44 whole turns
    SoundClips partWay = Looped(tone);
    partWay.LoopBeginsAt = 0.2557f; // near the top of a wave
    AudioMixer whole(1), begun(1);
    ASSERT_TRUE(whole.Start(0, Looped(tone), {}));
    ASSERT_TRUE(begun.Start(0, partWay, {}));
    const std::vector<float> all = Side(RenderFrames(whole, kRate / 2), 0);
    const std::vector<float> late = Side(RenderFrames(begun, kRate / 2), 0);

    EXPECT_LT(std::abs(late[0]), 0.01f);
    const auto passed = static_cast<std::size_t>(partWay.LoopBeginsAt * static_cast<float>(tone.FrameCount()));
    for (std::size_t frame = kFadeFrames; frame + passed + 1 < all.size(); ++frame)
        ASSERT_NEAR(late[frame], all[frame + passed], 0.06f) << frame;
}

TEST(AudioMixer, WhatDoesNotLoopOrIsGivenNoPlaceInItsClipBeginsAtItsBeginning)
{
    const AudioClip clip = Constant(4800, 0.5f);
    const auto first = [&](bool looping, float beginsAt) {
        AudioMixer mixer(1);
        EXPECT_TRUE(mixer.Start(0, { .Body = &clip, .Looping = looping, .LoopBeginsAt = beginsAt }, {}));
        return RenderFrames(mixer, 480);
    };
    const std::vector<float> whole = first(false, 0.0f);
    EXPECT_EQ(first(false, 0.5f), whole) << "played once, its attack is not softened";
    for (const float nowhere : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.0f, -1.0f })
        EXPECT_EQ(first(true, nowhere), whole) << nowhere;
}

TEST(AudioMixer, ALoopLetGoGoesToItsEndInTheNextBlockAndIsOverWithIt)
{
    const AudioClip body = Constant(100, 0.1f);
    const AudioClip end = Constant(2000, 0.5f);
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, { .Body = &body, .End = &end, .Looping = true }, { .Pan = -1.0f }));
    (void)RenderFrames(mixer, 4800);
    mixer.LetGo(0);
    const std::vector<float> after = Side(RenderFrames(mixer, 1000), 0);
    EXPECT_NEAR(after[0], 0.1f, 5e-3f);
    EXPECT_GT(after[24], 0.12f) << "half a millisecond in, the end is already there";
    EXPECT_NEAR(after[241], 0.5f, 1e-3f) << "and after five it is all there is";
    EXPECT_LT(LargestStep(after), 0.003f) << "with no click between them";
    mixer.LetGo(0);
    (void)RenderFrames(mixer, 999);
    EXPECT_TRUE(mixer.IsSounding(0)) << "letting go twice does not start it again";
    (void)RenderFrames(mixer, 2);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, LetGoWithNoEndItFadesOut)
{
    const AudioClip clip = Constant(4800, 0.5f);
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, Looped(clip), {}));
    (void)RenderFrames(mixer, 480);
    mixer.LetGo(0);
    (void)RenderFrames(mixer, 100);
    EXPECT_TRUE(mixer.IsSounding(0));
    (void)RenderFrames(mixer, 200);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, OneAlreadyInItsEndIsNotSentBackToTheStartOfIt)
{
    const AudioClip body = Constant(500, 0.1f);
    const AudioClip end = Constant(1000, 0.5f);
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, { .Body = &body, .End = &end }, {}));
    (void)RenderFrames(mixer, 1000);
    mixer.LetGo(0);
    (void)RenderFrames(mixer, 501);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, AnEndWaitsWhilePausedAndPassesInTimeWhileSilent)
{
    const AudioClip body = Constant(100, 0.1f);
    const AudioClip end = Constant(1000, 0.5f);
    const SoundClips clips{ .Body = &body, .End = &end, .Looping = true };
    AudioMixer mixer(2);
    ASSERT_TRUE(mixer.Start(0, clips, {}));
    ASSERT_TRUE(mixer.Start(1, clips, { .Gain = 0.0f }));
    (void)RenderFrames(mixer, 480);
    mixer.SetPaused(0, true);
    mixer.LetGo(0);
    mixer.LetGo(1);
    (void)RenderFrames(mixer, 999);
    EXPECT_TRUE(mixer.IsSounding(1));
    (void)RenderFrames(mixer, 2000);
    EXPECT_FALSE(mixer.IsSounding(1));
    EXPECT_TRUE(mixer.IsSounding(0));
    mixer.SetPaused(0, false);
    EXPECT_GT(Loudness(Side(RenderFrames(mixer, 700), 0)), 0.2f);
    (void)RenderFrames(mixer, 1000);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, AnEndShorterThanItsFadeDoesNotClick)
{
    const AudioClip body = Constant(4800, 0.5f);
    const AudioClip end = Constant(20, 0.1f);
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, { .Body = &body, .End = &end, .Looping = true }, { .Pan = -1.0f }));
    (void)RenderFrames(mixer, 480);
    mixer.LetGo(0);
    EXPECT_LT(LargestStep(Side(RenderFrames(mixer, 960), 0)), 0.02f);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, ASoundStoppedInTimeIsSilentAndGoesOnFromThere)
{
    const AudioClip clip = Constant(4800, 0.5f);
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, Once(clip), {}));
    (void)RenderFrames(mixer, 480);
    mixer.Set(0, { .Pitch = 0.0f });
    (void)RenderFrames(mixer, 9600);
    EXPECT_EQ(Loudness(Side(RenderFrames(mixer, 480), 0)), 0.0f);
    mixer.Set(0, {});
    EXPECT_GT(Loudness(Side(RenderFrames(mixer, 1000), 0)), 0.2f);
    (void)RenderFrames(mixer, 4000);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(AudioMixer, ClipsThatCannotRunIntoEachOtherAreRefused)
{
    const AudioClip mono = Constant(100, 0.5f);
    const AudioClip stereo = Constant(100, 0.5f, 2);
    const AudioClip slower = Tone(440.0f, 100, 0.5f, 22050);
    const AudioClip empty;
    AudioMixer mixer(1);
    EXPECT_FALSE(mixer.Start(0, { .Start = &stereo, .Body = &mono }, {}));
    EXPECT_FALSE(mixer.Start(0, { .Body = &mono, .End = &slower }, {}));
    EXPECT_FALSE(mixer.Start(0, { .Start = &empty, .Body = &mono }, {}));
    EXPECT_FALSE(mixer.Start(0, { .End = &mono }, {}));
}
