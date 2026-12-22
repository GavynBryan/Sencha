// A track's opening runs into its loop, and the loop into itself, with no frame lost or added.

#include "../../engine/src/audio/TrackDecoder.h"
#include "AudioOggFixture.h"

#include <audio/AudioClipLoader.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace
{
std::span<const std::byte> SineBytes()
{
    return std::as_bytes(std::span(kSineOggFixture));
}

std::shared_ptr<const CompressedClip> Sine()
{
    std::optional<CompressedClip> clip = LoadCompressedClipFromOggBytes(SineBytes());
    EXPECT_TRUE(clip.has_value());
    return std::make_shared<const CompressedClip>(clip.value_or(CompressedClip{}));
}

std::vector<std::int16_t> ReadIn(TrackDecoder& track, std::size_t pieceFrames, std::size_t frames)
{
    std::vector<std::int16_t> all;
    while (all.size() < frames)
    {
        std::vector<std::int16_t> piece(std::min(pieceFrames, frames - all.size()));
        const std::size_t read = track.Read(piece);
        all.insert(all.end(), piece.begin(), piece.begin() + static_cast<std::ptrdiff_t>(read));
        if (read < piece.size())
            break;
    }
    return all;
}
} // namespace

TEST(TrackDecoder, TheOpeningAndEveryTimeRoundTheLoopAreWholeAndTouch)
{
    const std::optional<AudioClip> sine = LoadAudioClipFromOggBytes(SineBytes());
    ASSERT_TRUE(sine.has_value());
    ASSERT_EQ(sine->FrameCount(), 1024u);
    // 1024 divides the length evenly, so a piece ends exactly where the loop does.
    for (const std::size_t piece : { std::size_t{ 333 }, std::size_t{ 1024 }, std::size_t{ 5000 } })
    {
        TrackDecoder track(Sine(), Sine());
        const std::vector<std::int16_t> heard = ReadIn(track, piece, 10000);
        ASSERT_EQ(heard.size(), 10000u);
        for (std::size_t frame = 0; frame < heard.size(); ++frame)
            ASSERT_EQ(heard[frame], sine->Samples[frame % 1024]) << "frame " << frame << " in pieces of " << piece;
    }
}

TEST(TrackDecoder, WithNoLoopItEndsWithItsOpeningAndStaysThere)
{
    TrackDecoder track(Sine(), nullptr);
    EXPECT_EQ(ReadIn(track, 1000, 10000).size(), 1024u);
    std::vector<std::int16_t> more(100);
    EXPECT_EQ(track.Read(more), 0u);
}

TEST(TrackDecoder, ARecordingThatCannotBeDecodedEndsRatherThanGoingRoundForEver)
{
    const auto broken = std::make_shared<const CompressedClip>(
        CompressedClip{ .Vorbis = { std::byte{ 1 } }, .SampleRate = 48000, .ChannelCount = 1, .FrameCount = 9 });
    TrackDecoder track(nullptr, broken);
    std::vector<std::int16_t> samples(100);
    EXPECT_EQ(track.Read(samples), 0u);
}

TEST(TrackDecoder, OnlyRecordingsThatAreAlikeRunIntoEachOther)
{
    const CompressedClip stereo{ .Vorbis = { std::byte{ 1 } }, .SampleRate = 48000, .ChannelCount = 2, .FrameCount = 9 };
    CompressedClip other = stereo;
    EXPECT_TRUE(TrackDecoder::CanJoin(&stereo, &other));
    EXPECT_TRUE(TrackDecoder::CanJoin(&stereo, nullptr));
    EXPECT_TRUE(TrackDecoder::CanJoin(nullptr, &stereo));
    EXPECT_FALSE(TrackDecoder::CanJoin(nullptr, nullptr));
    other.SampleRate = 44100;
    EXPECT_FALSE(TrackDecoder::CanJoin(&stereo, &other));
    other = stereo;
    other.ChannelCount = 1;
    EXPECT_FALSE(TrackDecoder::CanJoin(&stereo, &other));
    other.ChannelCount = 6;
    EXPECT_FALSE(TrackDecoder::CanJoin(&other, nullptr));
}
