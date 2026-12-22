#include <core/serialization/HashedChunkFile.h>

#include <core/hash/ContentHash.h>

#include <cstring>

namespace
{
    constexpr std::uint32_t kHashVersion = 1;
}

HashedChunkFileWriter::HashedChunkFileWriter(std::uint32_t magic, std::uint32_t version)
{
    Ok = WriteBinaryHeader(Bytes, magic, version);
}

bool HashedChunkFileWriter::HashChunk(std::uint32_t id)
{
    const std::uint64_t hash = HashBytes64(std::string_view(Stream.str()));
    return Chunk(id, kHashVersion, [&] { return Bytes.Write(hash); });
}

std::vector<std::byte> HashedChunkFileWriter::Finish(std::uint32_t hashChunkId)
{
    if (!HashChunk(hashChunkId))
        return {};
    const std::string body = Stream.str();
    std::vector<std::byte> bytes(body.size());
    std::memcpy(bytes.data(), body.data(), body.size());
    return bytes;
}

namespace
{
    struct PlacedChunk
    {
        ChunkHeader Header;
        std::span<const std::byte> Payload;
    };

    HashedChunkFileRead Fail(std::string* error, std::string message)
    {
        if (error != nullptr)
            *error = std::move(message);
        return HashedChunkFileRead::Refused;
    }

    std::istringstream StreamOver(std::span<const std::byte> bytes)
    {
        return std::istringstream(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                                  std::ios::binary);
    }

    // The chunks before the hash, once the hash agrees with every byte before it.
    // Otherwise what is wrong, to follow the subject.
    std::string PlaceHashedChunks(std::span<const std::byte> bytes, std::uint32_t hashChunk,
                                  std::vector<PlacedChunk>& chunks)
    {
        std::size_t offset = sizeof(BinaryHeader);
        while (offset < bytes.size())
        {
            const std::span<const std::byte> covered = bytes.first(offset);
            std::span<const std::byte> rest = bytes.subspan(offset);
            PlacedChunk chunk;
            if (rest.size() < sizeof(ChunkHeader))
                return "is cut short in a chunk header";
            std::memcpy(&chunk.Header, rest.data(), sizeof(ChunkHeader));
            rest = rest.subspan(sizeof(ChunkHeader));
            if (chunk.Header.Size > rest.size())
                return "is cut short in a chunk";
            chunk.Payload = rest.first(chunk.Header.Size);
            if (chunk.Header.Id != hashChunk)
            {
                chunks.push_back(chunk);
                offset += sizeof(ChunkHeader) + chunk.Header.Size;
                continue;
            }
            std::uint64_t stored = 0;
            if (chunk.Header.Version != kHashVersion || chunk.Payload.size() != sizeof(stored))
                return "has a malformed hash";
            std::memcpy(&stored, chunk.Payload.data(), sizeof(stored));
            if (stored != HashBytes64(covered))
                return "does not match its hash";
            return rest.size() == chunk.Payload.size() ? std::string() : "has data after its hash";
        }
        return "has no hash";
    }
}

HashedChunkFileRead ReadHashedChunkFile(std::span<const std::byte> bytes, const HashedChunkFileFormat& format,
                         const std::function<bool(const ChunkHeader&, BinaryReader&)>& read, std::string* error)
{
    const std::string subject(format.Subject);
    BinaryHeader header;
    if (bytes.size() >= sizeof(header))
        std::memcpy(&header, bytes.data(), sizeof(header));
    if (bytes.size() < sizeof(header) || header.Magic != format.Magic)
        return Fail(error, "not a " + subject);
    if (header.Version < format.OldestVersion || header.Version > format.Version)
    {
        const HashedChunkFileRead refused =
            Fail(error, subject + " version " + std::to_string(header.Version) + " " + std::string(format.VersionAdvice));
        return header.Version > format.Version ? HashedChunkFileRead::Newer : refused;
    }

    std::vector<PlacedChunk> chunks;
    if (const std::string wrong = PlaceHashedChunks(bytes, format.HashChunk, chunks); !wrong.empty())
        return Fail(error, subject + " " + wrong);
    for (const PlacedChunk& chunk : chunks)
    {
        std::istringstream payload = StreamOver(chunk.Payload);
        BinaryReader reader(payload);
        if (!read(chunk.Header, reader))
            return Fail(error, "malformed " + subject + " chunk");
    }
    return HashedChunkFileRead::Read;
}
