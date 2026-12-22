#include <core/hash/ContentHash.h>
#include <core/serialization/FourCC.h>
#include <core/serialization/HashedChunkFile.h>

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace
{
constexpr std::uint32_t kMagic = MakeFourCC('T', 'E', 'S', 'T');
constexpr std::uint32_t kNumbers = MakeFourCC('N', 'U', 'M', 'S');
constexpr std::uint32_t kHash = MakeFourCC('H', 'A', 'S', 'H');

const HashedChunkFileFormat kFormat{ .Magic = kMagic, .OldestVersion = 1, .NewestVersion = 1, .HashChunk = kHash,
                                     .Subject = "test file", .VersionAdvice = "is not this build's" };

HashedChunkFileWriter TwoChunks()
{
    HashedChunkFileWriter file(kMagic, 1);
    for (const std::uint32_t number : { 7u, 9u })
        file.Chunk(kNumbers, 1, [&] { return file.Writer().Write(number); });
    return file;
}

template <typename T>
void Append(std::vector<std::byte>& bytes, const T& value)
{
    const std::size_t at = bytes.size();
    bytes.resize(at + sizeof(value));
    std::memcpy(bytes.data() + at, &value, sizeof(value));
}
} // namespace

TEST(HashedChunkFile, NoChunkIsReadUntilTheHashAgrees)
{
    std::vector<std::byte> bytes = TwoChunks().Finish(kHash);
    int reads = 0;
    const auto count = [&](const ChunkHeader&, BinaryReader&) { return ++reads > 0; };
    std::string error;
    ASSERT_EQ(ReadHashedChunkFile(bytes, kFormat, count, &error), HashedChunkFileRead::Read) << error;
    EXPECT_EQ(reads, 2);

    bytes[sizeof(BinaryHeader) + sizeof(ChunkHeader)] ^= std::byte{ 1 };
    reads = 0;
    EXPECT_EQ(ReadHashedChunkFile(bytes, kFormat, count, &error), HashedChunkFileRead::Refused);
    EXPECT_EQ(reads, 0);
}

TEST(HashedChunkFile, APayloadReaderCannotReachTheNextChunk)
{
    const std::vector<std::byte> bytes = TwoChunks().Finish(kHash);
    const auto readTooMuch = [](const ChunkHeader&, BinaryReader& reader) {
        std::uint32_t own = 0;
        std::uint32_t next = 0;
        return reader.Read(own) && reader.Read(next);
    };
    EXPECT_EQ(ReadHashedChunkFile(bytes, kFormat, readTooMuch, nullptr), HashedChunkFileRead::Refused);
}

// The hash value agrees in every case below; only the chunk around it is wrong.
TEST(HashedChunkFile, RefusesAMisshapenHashChunk)
{
    const std::vector<std::byte> whole = TwoChunks().Finish(kHash);
    const std::size_t hashAt = whole.size() - sizeof(ChunkHeader) - sizeof(std::uint64_t);
    const std::vector<std::byte> body(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(hashAt));
    const auto reads = [&](std::uint32_t statedSize, std::size_t extra, std::uint32_t version = 1) {
        std::vector<std::byte> bytes = body;
        Append(bytes, ChunkHeader{ .Id = kHash, .Version = version, .Size = statedSize });
        Append(bytes, HashBytes64(body));
        bytes.resize(bytes.size() + extra);
        return ReadHashedChunkFile(bytes, kFormat, [](const ChunkHeader&, BinaryReader&) { return true; }, nullptr)
            == HashedChunkFileRead::Read;
    };
    EXPECT_TRUE(reads(8, 0));
    EXPECT_FALSE(reads(8, 1)) << "data after the hash";
    EXPECT_FALSE(reads(9, 1)) << "a hash chunk larger than a hash";
    EXPECT_FALSE(reads(0, 0)) << "a hash chunk smaller than a hash";
    EXPECT_FALSE(reads(0xFFFFFFFFu, 0)) << "a size past the end of the file";
    EXPECT_FALSE(reads(8, 0, 2)) << "a hash of a kind this build does not know";
}
