#include <assets/probes/ProbeVolumeFormat.h>

#include <core/serialization/HashedChunkFile.h>
#include <core/serialization/Serialize.h>
#include <math/HalfFloat.h>
#include <math/MathSchemas.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace
{
    ProbeVolumeRecord MakeVolume(std::uint32_t stableIndex, std::uint32_t dims)
    {
        ProbeVolumeRecord volume;
        volume.Grid.Origin = Vec3d(1.0f, 2.0f, 3.0f) * static_cast<float>(stableIndex + 1);
        volume.Grid.CellSize = 0.5f + 0.25f * static_cast<float>(stableIndex);
        volume.Grid.DimsX = dims;
        volume.Grid.DimsY = dims;
        volume.Grid.DimsZ = dims;
        volume.Priority = static_cast<std::int32_t>(stableIndex) - 1;
        volume.StableIndex = stableIndex;

        const std::uint32_t halves =
            volume.Grid.PointCount() * kProbeShChannels * kProbeShCoefficients;
        volume.ShHalf.resize(halves);
        for (std::uint32_t i = 0; i < halves; ++i)
            volume.ShHalf[i] = FloatToHalf(0.01f * static_cast<float>(i + stableIndex));

        std::vector<std::uint8_t> flags(volume.Grid.PointCount());
        for (std::uint32_t i = 0; i < flags.size(); ++i)
            flags[i] = (i % 3 == 0) ? 1 : 0;
        volume.ValidityBits = PackValidityBits(flags);
        return volume;
    }

    void WriteTable(HashedChunkFileWriter& chunks, const GridTransform3d& grid)
    {
        BinaryWriter& writer = chunks.Writer();
        chunks.Chunk(kProbeChunkVolumeTable, 1, [&] {
            return Serialize(writer, std::uint32_t{ 1 }) && Serialize(writer, grid.Origin)
                && Serialize(writer, grid.CellSize) && Serialize(writer, grid.DimsX) && Serialize(writer, grid.DimsY)
                && Serialize(writer, grid.DimsZ) && Serialize(writer, std::int32_t{ 0 })
                && Serialize(writer, std::uint32_t{ 0 });
        });
    }

    void WriteSh(HashedChunkFileWriter& chunks, const std::vector<std::uint16_t>& halves)
    {
        chunks.Chunk(kProbeChunkShL1, 1, [&] {
            return Serialize(chunks.Writer(), std::uint32_t{ 0 }) && SerializeTrivialArray(chunks.Writer(), halves);
        });
    }
}

TEST(ProbeVolumeFormat, RoundTripsVolumesShAndValidity)
{
    ProbeVolumeFile file;
    file.Volumes.push_back(MakeVolume(0, 2));
    file.Volumes.push_back(MakeVolume(1, 3));

    ProbeVolumeFile loaded;
    std::string error;
    ASSERT_TRUE(DecodeProbeVolumeFile(EncodeProbeVolumeFile(file), loaded, &error)) << error;

    ASSERT_EQ(loaded.Volumes.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i)
    {
        const ProbeVolumeRecord& expected = file.Volumes[i];
        const ProbeVolumeRecord& actual = loaded.Volumes[i];
        EXPECT_FLOAT_EQ(actual.Grid.Origin.X, expected.Grid.Origin.X);
        EXPECT_FLOAT_EQ(actual.Grid.CellSize, expected.Grid.CellSize);
        EXPECT_EQ(actual.Grid.DimsX, expected.Grid.DimsX);
        EXPECT_EQ(actual.Grid.DimsZ, expected.Grid.DimsZ);
        EXPECT_EQ(actual.Priority, expected.Priority);
        EXPECT_EQ(actual.StableIndex, expected.StableIndex);
        EXPECT_EQ(actual.ShHalf, expected.ShHalf);
        EXPECT_EQ(actual.ValidityBits, expected.ValidityBits);
    }
}

TEST(ProbeVolumeFormat, ValidityChunkIsOptional)
{
    ProbeVolumeFile file;
    file.Volumes.push_back(MakeVolume(0, 2));
    file.Volumes[0].ValidityBits.clear();

    ProbeVolumeFile loaded;
    std::string error;
    ASSERT_TRUE(DecodeProbeVolumeFile(EncodeProbeVolumeFile(file), loaded, &error)) << error;
    ASSERT_EQ(loaded.Volumes.size(), 1u);
    EXPECT_TRUE(loaded.Volumes[0].ValidityBits.empty());
    EXPECT_FALSE(loaded.Volumes[0].ShHalf.empty());
}

TEST(ProbeVolumeFormat, HoldsSixtyFiveThousandVolumesAndWritesNoMore)
{
    ProbeVolumeFile file;
    file.Volumes.assign(1u << 16, MakeVolume(0, 1));
    ProbeVolumeFile loaded;
    ASSERT_TRUE(DecodeProbeVolumeFile(EncodeProbeVolumeFile(file), loaded, nullptr));
    EXPECT_EQ(loaded.Volumes.size(), file.Volumes.size());

    file.Volumes.push_back(MakeVolume(0, 1));
    EXPECT_TRUE(EncodeProbeVolumeFile(file).empty());
}

TEST(ProbeVolumeFormat, UnknownChunksSkipForwardCompatibly)
{
    const ProbeVolumeRecord volume = MakeVolume(0, 2);
    HashedChunkFileWriter chunks(kProbeFileMagic, kProbeFormatVersion);
    WriteTable(chunks, volume.Grid);
    chunks.Chunk(MakeFourCC('W', 'H', 'A', 'T'), 9,
                 [&] { return Serialize(chunks.Writer(), std::uint64_t{ 0xDEADBEEFCAFEBABEull }); });
    WriteSh(chunks, volume.ShHalf);

    ProbeVolumeFile loaded;
    std::string error;
    ASSERT_TRUE(DecodeProbeVolumeFile(chunks.Finish(kProbeChunkHash), loaded, &error)) << error;
    ASSERT_EQ(loaded.Volumes.size(), 1u);
    EXPECT_EQ(loaded.Volumes[0].ShHalf, volume.ShHalf);
}

TEST(ProbeVolumeFormat, RefusesAnotherFormatVersionSayingToRecook)
{
    HashedChunkFileWriter chunks(kProbeFileMagic, kProbeFormatVersion - 1);
    ProbeVolumeFile loaded;
    std::string error;
    EXPECT_FALSE(DecodeProbeVolumeFile(chunks.Finish(kProbeChunkHash), loaded, &error));
    EXPECT_NE(error.find("recook"), std::string::npos) << error;
}

// Dimensions whose product wraps to a small 32-bit count must not pass for that count.
TEST(ProbeVolumeFormat, RefusesGridsNothingCanSample)
{
    const auto refuses = [](GridTransform3d grid) {
        HashedChunkFileWriter chunks(kProbeFileMagic, kProbeFormatVersion);
        WriteTable(chunks, grid);
        WriteSh(chunks, {});
        ProbeVolumeFile loaded;
        return !DecodeProbeVolumeFile(chunks.Finish(kProbeChunkHash), loaded, nullptr);
    };
    EXPECT_TRUE(refuses({ .Origin = {}, .DimsX = 1u << 16, .DimsY = 1u << 16, .DimsZ = 1 }));
    EXPECT_TRUE(refuses({ .Origin = {}, .DimsX = 1u << 31, .DimsY = 1u << 31, .DimsZ = 4 }));
    EXPECT_TRUE(refuses({ .Origin = {}, .DimsX = 0, .DimsY = 2, .DimsZ = 2 }));
    EXPECT_TRUE(refuses({ .Origin = {}, .CellSize = 0.0f }));
    EXPECT_TRUE(refuses({ .Origin = {}, .CellSize = std::numeric_limits<float>::quiet_NaN() }));
}

TEST(ProbeVolumeFormat, RefusesAMissingShortOrRepeatedPayload)
{
    const ProbeVolumeRecord volume = MakeVolume(0, 2);
    const auto decodes = [&](const std::vector<std::vector<std::uint16_t>>& payloads) {
        HashedChunkFileWriter chunks(kProbeFileMagic, kProbeFormatVersion);
        WriteTable(chunks, volume.Grid);
        for (const std::vector<std::uint16_t>& halves : payloads)
            WriteSh(chunks, halves);
        ProbeVolumeFile loaded;
        return DecodeProbeVolumeFile(chunks.Finish(kProbeChunkHash), loaded, nullptr);
    };
    std::vector<std::uint16_t> cut = volume.ShHalf;
    cut.pop_back();
    EXPECT_TRUE(decodes({ volume.ShHalf }));
    EXPECT_FALSE(decodes({}));
    EXPECT_FALSE(decodes({ cut }));
    EXPECT_FALSE(decodes({ volume.ShHalf, volume.ShHalf }));
}

TEST(ProbeVolumeFormat, RefusesEveryTruncationAndFlippedByte)
{
    ProbeVolumeFile file;
    file.Volumes.push_back(MakeVolume(0, 2));
    const std::vector<std::byte> whole = EncodeProbeVolumeFile(file);
    ASSERT_FALSE(whole.empty());
    ProbeVolumeFile loaded;
    for (std::size_t size = 0; size < whole.size(); ++size)
        EXPECT_FALSE(DecodeProbeVolumeFile(std::span(whole).first(size), loaded, nullptr)) << size;
    for (std::size_t at = 0; at < whole.size(); ++at)
    {
        std::vector<std::byte> flipped = whole;
        flipped[at] ^= std::byte{ 0x40 };
        EXPECT_FALSE(DecodeProbeVolumeFile(flipped, loaded, nullptr)) << at;
    }
}

TEST(ProbeVolumeFormat, HalfConversionRoundTripsExactValuesAndRounds)
{
    // Values exactly representable in fp16 survive the round trip bit-exact.
    const float exact[] = { 0.0f, 1.0f, -2.0f, 0.5f, 1024.0f, 0.09997559f };
    for (const float value : exact)
        EXPECT_FLOAT_EQ(HalfToFloat(FloatToHalf(value)), value);

    // fp16 relative precision is about 1/1024; arbitrary values land within it.
    const float arbitrary[] = { 0.1f, 3.14159f, -123.456f, 0.001234f };
    for (const float value : arbitrary)
    {
        const float back = HalfToFloat(FloatToHalf(value));
        EXPECT_NEAR(back, value, std::abs(value) / 900.0f);
    }

    // Determinism: the same input always packs to the same bits.
    EXPECT_EQ(FloatToHalf(0.1f), FloatToHalf(0.1f));

    // Overflow saturates to infinity; sign survives.
    EXPECT_EQ(FloatToHalf(1e6f), 0x7C00u);
    EXPECT_EQ(FloatToHalf(-1e6f), 0xFC00u);
}

TEST(ProbeVolumeFormat, ValidityBitsPackAndQuery)
{
    const std::uint8_t flags[] = { 1, 0, 0, 1, 1, 0, 0, 0, 1, 0 };
    const std::vector<std::uint8_t> bits = PackValidityBits(flags);
    ASSERT_EQ(bits.size(), 2u);
    EXPECT_TRUE(ValidityBitSet(bits, 0));
    EXPECT_FALSE(ValidityBitSet(bits, 1));
    EXPECT_TRUE(ValidityBitSet(bits, 3));
    EXPECT_TRUE(ValidityBitSet(bits, 4));
    EXPECT_TRUE(ValidityBitSet(bits, 8));
    EXPECT_FALSE(ValidityBitSet(bits, 9));
    // Out-of-range queries answer false instead of reading past the span.
    EXPECT_FALSE(ValidityBitSet(bits, 200));
}
