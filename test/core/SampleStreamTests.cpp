// A sound still being decoded plays as the finished clip would, and running dry is a fade and a
// wait, never a click or a skip.

#include "../../engine/src/audio/mix/ThreadedMixer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <numbers>
#include <span>
#include <thread>
#include <vector>

namespace
{
constexpr std::uint32_t kRate = AudioMixer::kSampleRate;

AudioClip StereoTone(std::size_t frames)
{
    AudioClip clip{ .Samples = {}, .SampleRate = kRate, .ChannelCount = 2 };
    for (std::size_t frame = 0; frame < frames; ++frame)
    {
        const double turn = 2.0 * std::numbers::pi * 300.0 * static_cast<double>(frame) / kRate;
        clip.Samples.push_back(static_cast<std::int16_t>(std::lround(std::sin(turn) * 16000.0)));
        clip.Samples.push_back(static_cast<std::int16_t>(std::lround(std::cos(turn) * 9000.0)));
    }
    return clip;
}

// Writes as much of what is left of `clip` as there is room for, and finishes with its end.
void Fill(SampleRing& ring, const AudioClip& clip, std::size_t mostFrames = static_cast<std::size_t>(-1))
{
    const std::size_t left = clip.FrameCount() - ring.FramesWritten();
    const std::size_t frames = std::min({ left, mostFrames, static_cast<std::size_t>(ring.FramesOfRoom()) });
    ring.Write(std::span(clip.Samples).subspan(ring.FramesWritten() * 2, frames * 2));
    if (ring.FramesWritten() == clip.FrameCount())
        ring.Finish();
}

std::vector<float> RenderFrames(AudioMixer& mixer, std::size_t frames)
{
    std::vector<float> stereo(frames * 2);
    mixer.Render(stereo);
    return stereo;
}

float Peak(std::span<const float> samples)
{
    float peak = 0.0f;
    for (const float sample : samples)
        peak = std::max(peak, std::abs(sample));
    return peak;
}

float LargestStep(std::span<const float> stereo)
{
    float largest = 0.0f;
    for (std::size_t at = 2; at < stereo.size(); ++at)
        largest = std::max(largest, std::abs(stereo[at] - stereo[at - 2]));
    return largest;
}
} // namespace

TEST(SampleStream, PlaysAsTheClipWouldAtAnySpeed)
{
    const AudioClip tone = StereoTone(40000);
    for (const float pitch : { 1.0f, 0.77f, 1.31f })
    {
        AudioMixer whole(1);
        ASSERT_TRUE(whole.Start(0, SoundClips{ .Body = &tone }, { .Pitch = pitch }));
        SampleRing ring(7001, 2, kRate); // the pieces wrap round it at odd places
        AudioMixer pieces(1);
        Fill(ring, tone);
        ASSERT_TRUE(pieces.Start(0, ring, { .Pitch = pitch }));
        for (int block = 0; whole.IsSounding(0) && block < 1000; ++block)
        {
            ASSERT_EQ(RenderFrames(whole, 512), RenderFrames(pieces, 512)) << "block " << block << " at " << pitch;
            ASSERT_EQ(whole.IsSounding(0), pieces.IsSounding(0));
            Fill(ring, tone);
        }
        EXPECT_FALSE(whole.IsSounding(0));
    }
}

TEST(SampleStream, RunningDryItFadesWaitsAndGoesOnFromThere)
{
    const AudioClip tone = StereoTone(kRate * 2);
    AudioMixer unbroken(1);
    ASSERT_TRUE(unbroken.Start(0, SoundClips{ .Body = &tone }, {}));
    const float smooth = LargestStep(RenderFrames(unbroken, 9600));

    SampleRing ring(kRate, 2, kRate);
    AudioMixer mixer(1);
    Fill(ring, tone, 10000);
    ASSERT_TRUE(mixer.Start(0, ring, {}));
    std::vector<float> heard;
    const auto play = [&](int blocks) {
        for (int block = 0; block < blocks; ++block)
        {
            const std::vector<float> part = RenderFrames(mixer, 480);
            heard.insert(heard.end(), part.begin(), part.end());
        }
        return Peak(std::span(heard).last(960));
    };
    EXPECT_EQ(play(30), 0.0f) << "it has nothing left to play";
    EXPECT_TRUE(mixer.IsSounding(0));
    const std::uint32_t room = ring.FramesOfRoom();
    EXPECT_EQ(play(30), 0.0f);
    EXPECT_EQ(ring.FramesOfRoom(), room) << "it waits where it is";

    Fill(ring, tone, 2000);
    EXPECT_EQ(play(2), 0.0f) << "too little to go on with: it would stop again at once";
    Fill(ring, tone);
    EXPECT_GT(play(4), 0.2f);
    EXPECT_LT(LargestStep(heard), smooth * 1.2f) << "neither going nor coming back is a click";
}

TEST(SampleStream, OneThatHasRunDryStillStops)
{
    const AudioClip tone = StereoTone(4000);
    SampleRing ring(8000, 2, kRate);
    ring.Write(std::span(tone.Samples).first(2000));
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, ring, {}));
    (void)RenderFrames(mixer, 4800);
    ASSERT_TRUE(mixer.IsSounding(0));
    mixer.LetGo(0);
    (void)RenderFrames(mixer, 480);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(SampleStream, ASilentOneKeepsTimeAndMakesRoom)
{
    const AudioClip tone = StereoTone(20000);
    SampleRing ring(20000, 2, kRate);
    Fill(ring, tone);
    AudioMixer mixer(1);
    ASSERT_TRUE(mixer.Start(0, ring, { .Gain = 0.0f }));
    (void)RenderFrames(mixer, 9600);
    EXPECT_NEAR(static_cast<double>(ring.FramesOfRoom()), 9600.0, 2.0);
    (void)RenderFrames(mixer, 10400);
    EXPECT_FALSE(mixer.IsSounding(0));
}

TEST(SampleStream, IsKeptUntilItsFadeIsOver)
{
    const AudioClip tone = StereoTone(20000);
    auto ring = std::make_shared<SampleRing>(20000, 2, kRate);
    Fill(*ring, tone);
    ThreadedMixer mixer(1);
    mixer.Start(0, ring, {});
    std::vector<float> block(128);
    mixer.Render(block);
    mixer.Stop(0);
    mixer.Render(block);
    mixer.ReleaseFinished();
    EXPECT_EQ(ring.use_count(), 2);
    block.resize(960);
    mixer.Render(block);
    mixer.ReleaseFinished();
    EXPECT_EQ(ring.use_count(), 1);
}

TEST(SampleStream, WrittenOnOneThreadAndHeardOnAnotherNothingIsLost)
{
    constexpr std::int64_t kFrames = 200000;
    SampleRing ring(1000, 1, kRate);
    std::atomic<bool> allInOrder = true;
    std::thread device([&] {
        for (std::int64_t next = 0; next < kFrames;)
        {
            const std::int64_t ready = ring.FramesReadable();
            for (; next < ready; ++next)
                if (ring.At(next, 0) != SampleToFloat(static_cast<std::int16_t>(next % 30000)))
                    allInOrder = false;
            ring.GiveBackBefore(next);
        }
    });
    std::vector<std::int16_t> piece;
    for (std::int64_t next = 0; next < kFrames;)
    {
        piece.clear();
        const std::int64_t end = std::min<std::int64_t>(kFrames, next + std::min<std::uint32_t>(ring.FramesOfRoom(), 333));
        for (; next < end; ++next)
            piece.push_back(static_cast<std::int16_t>(next % 30000));
        ring.Write(piece);
    }
    device.join();
    EXPECT_TRUE(allInOrder.load());
}
