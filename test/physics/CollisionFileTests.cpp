#include <core/serialization/HashedChunkFile.h>
#include <physics/CollisionFile.h>

#include <gtest/gtest.h>

#include <span>
#include <string>
#include <vector>

namespace
{
const std::vector<std::byte> kShape{ std::byte{ 3 }, std::byte{ 1 }, std::byte{ 4 } };

std::vector<std::byte> FileOf(std::uint32_t format, std::uint32_t backend)
{
    HashedChunkFileWriter chunks(kCollisionFileMagic, format);
    chunks.Chunk(kCollisionChunkBackend, 1, [&] { return chunks.Writer().Write(backend); });
    chunks.Chunk(kCollisionChunkShape, 1, [&] {
        return chunks.Writer().WriteBytes(reinterpret_cast<const char*>(kShape.data()),
                                          static_cast<std::streamsize>(kShape.size()));
    });
    return chunks.Finish(kCollisionChunkHash);
}

std::string RefusalOf(std::span<const std::byte> bytes)
{
    std::vector<std::byte> shape;
    std::string error;
    EXPECT_FALSE(DecodeCollisionFile(bytes, shape, &error));
    EXPECT_TRUE(shape.empty()) << "a refused file hands nothing over";
    return error;
}
} // namespace

TEST(CollisionFile, TheShapeComesBackAsItWasGiven)
{
    const std::vector<std::byte> bytes = EncodeCollisionFile(kShape);
    EXPECT_EQ(bytes, FileOf(kCollisionFormatVersion, CollisionBackendVersion()));
    std::vector<std::byte> shape;
    std::string error;
    ASSERT_TRUE(DecodeCollisionFile(bytes, shape, &error)) << error;
    EXPECT_EQ(shape, kShape);
    EXPECT_TRUE(EncodeCollisionFile({}).empty());
}

TEST(CollisionFile, AnotherFormatOrPhysicsVersionIsRefusedAndSaysToRecook)
{
    const std::string format = RefusalOf(FileOf(kCollisionFormatVersion + 1, CollisionBackendVersion()));
    EXPECT_NE(format.find("recook"), std::string::npos) << format;

    const std::string backend = RefusalOf(FileOf(kCollisionFormatVersion, (4u << 16) | (2u << 8) | 1u));
    EXPECT_NE(backend.find("Jolt 4.2.1"), std::string::npos) << backend;
    EXPECT_NE(backend.find("recook"), std::string::npos) << backend;
}

TEST(CollisionFile, EveryTruncationAndEveryByteFlipIsRefused)
{
    const std::vector<std::byte> bytes = EncodeCollisionFile(kShape);
    for (std::size_t length = 0; length < bytes.size(); ++length)
        EXPECT_FALSE(RefusalOf(std::span(bytes).first(length)).empty()) << "cut to " << length;
    for (std::size_t i = 0; i < bytes.size(); ++i)
    {
        std::vector<std::byte> corrupt = bytes;
        corrupt[i] ^= std::byte{ 0xFF };
        EXPECT_FALSE(RefusalOf(corrupt).empty()) << "flip at " << i;
    }
}

TEST(CollisionFile, OneWithoutAShapeIsRefused)
{
    HashedChunkFileWriter chunks(kCollisionFileMagic, kCollisionFormatVersion);
    chunks.Chunk(kCollisionChunkBackend, 1, [&] { return chunks.Writer().Write(CollisionBackendVersion()); });
    EXPECT_NE(RefusalOf(chunks.Finish(kCollisionChunkHash)).find("no shape"), std::string::npos);
}
