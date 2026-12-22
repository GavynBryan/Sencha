#pragma once

#include <core/serialization/BinaryFormat.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// A BinaryHeader, versioned chunks, then one chunk holding the content hash of
// everything before it.
class HashedChunkFileWriter
{
public:
    HashedChunkFileWriter(std::uint32_t magic, std::uint32_t version);

    [[nodiscard]] BinaryWriter& Writer() { return Bytes; }

    template <typename WritePayload>
    bool Chunk(std::uint32_t id, std::uint32_t version, WritePayload&& writePayload)
    {
        ChunkWriter chunk;
        Ok = Ok && chunk.Begin(Bytes, id, version) && writePayload() && chunk.End(Bytes);
        return Ok;
    }

    // A chunk holding the content hash of every byte written before it.
    bool HashChunk(std::uint32_t id);

    // Empty when any write failed.
    [[nodiscard]] std::vector<std::byte> Finish(std::uint32_t hashChunkId);

private:
    std::ostringstream Stream{ std::ios::binary };
    BinaryWriter Bytes{ Stream };
    bool Ok = true;
};

struct HashedChunkFileFormat
{
    std::uint32_t Magic = 0;
    std::uint32_t OldestVersion = 0;
    std::uint32_t NewestVersion = 0;
    std::uint32_t HashChunk = 0;
    // "navigation file": names the file in every error.
    std::string_view Subject;
    // Said after a version this build cannot read.
    std::string_view VersionAdvice;
};

enum class HashedChunkFileRead : std::uint8_t
{
    Read,
    Refused,
    // The file's version is newer than the newest the format reads.
    Newer,
};

// Once the whole file agrees with its hash, calls `read` for each chunk with a reader over
// that chunk's payload alone; what `read` leaves unread is skipped.
[[nodiscard]] HashedChunkFileRead ReadHashedChunkFile(std::span<const std::byte> bytes, const HashedChunkFileFormat& format,
                                       const std::function<bool(const ChunkHeader&, BinaryReader&)>& read,
                                       std::string* error);
