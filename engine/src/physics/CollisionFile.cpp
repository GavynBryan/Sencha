#include <physics/CollisionFile.h>

#include <core/serialization/HashedChunkFile.h>

#include <Jolt/Jolt.h>

#include <cstring>
#include <format>

std::uint32_t CollisionBackendVersion()
{
    static_assert(JPH_VERSION_MINOR < 256 && JPH_VERSION_PATCH < 256);
    return (static_cast<std::uint32_t>(JPH_VERSION_MAJOR) << 16) | (JPH_VERSION_MINOR << 8) | JPH_VERSION_PATCH;
}

namespace
{
std::string BackendVersionText(std::uint32_t version)
{
    return std::format("{}.{}.{}", version >> 16, (version >> 8) & 0xFF, version & 0xFF);
}
} // namespace

std::vector<std::byte> EncodeCollisionFile(std::span<const std::byte> shape)
{
    if (shape.empty())
        return {};
    HashedChunkFileWriter chunks(kCollisionFileMagic, kCollisionFormatVersion);
    BinaryWriter& writer = chunks.Writer();
    chunks.Chunk(kCollisionChunkBackend, 1, [&] { return writer.Write(CollisionBackendVersion()); });
    chunks.Chunk(kCollisionChunkShape, 1, [&] {
        return writer.WriteBytes(reinterpret_cast<const char*>(shape.data()), static_cast<std::streamsize>(shape.size()));
    });
    return chunks.Finish(kCollisionChunkHash);
}

bool DecodeCollisionFile(std::span<const std::byte> bytes, std::vector<std::byte>& shape, std::string* error)
{
    shape.clear();
    const HashedChunkFileFormat format{ .Magic = kCollisionFileMagic,
                                        .OldestVersion = kCollisionFormatVersion,
                                        .NewestVersion = kCollisionFormatVersion,
                                        .HashChunk = kCollisionChunkHash,
                                        .Subject = "collision file",
                                        .VersionAdvice = "is not this build's (recook the zone)" };
    std::uint32_t backend = 0;
    const auto read = [&](const ChunkHeader& chunk, BinaryReader& reader) {
        if (chunk.Id == kCollisionChunkBackend)
            return reader.Read(backend);
        if (chunk.Id != kCollisionChunkShape)
            return true;
        shape.resize(chunk.Size);
        return reader.ReadBytes(reinterpret_cast<char*>(shape.data()), static_cast<std::streamsize>(shape.size()));
    };
    if (ReadHashedChunkFile(bytes, format, read, error) != HashedChunkFileRead::Read)
        return false;
    std::string wrong;
    if (backend != CollisionBackendVersion())
        wrong = std::format("collision file was written by Jolt {}, and this build has {} (recook the zone)",
                            BackendVersionText(backend), BackendVersionText(CollisionBackendVersion()));
    else if (shape.empty())
        wrong = "collision file has no shape";
    if (wrong.empty())
        return true;
    shape.clear();
    if (error != nullptr)
        *error = std::move(wrong);
    return false;
}

std::uint32_t CollisionBackendIn(std::span<const std::byte> bytes)
{
    if (bytes.size() < kCollisionBackendBytes)
        return 0;
    BinaryHeader file;
    ChunkHeader first;
    std::uint32_t backend = 0;
    std::memcpy(&file, bytes.data(), sizeof(file));
    std::memcpy(&first, bytes.data() + sizeof(file), sizeof(first));
    std::memcpy(&backend, bytes.data() + sizeof(file) + sizeof(first), sizeof(backend));
    return file.Magic == kCollisionFileMagic && first.Id == kCollisionChunkBackend ? backend : 0;
}
