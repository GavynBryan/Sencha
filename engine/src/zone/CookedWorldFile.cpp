#include <zone/CookedWorldFile.h>

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/serialization/HashedChunkFile.h>
#include <zone/WorldPartitionManifest.h>

#include <optional>
#include <utility>

std::vector<std::byte> EncodeCookedWorld(const WorldPartitionManifest& manifest)
{
    const std::string text = JsonStringify(WriteWorldPartitionManifest(manifest));
    HashedChunkFileWriter chunks(kCookedWorldFileMagic, kCookedWorldFormatVersion);
    chunks.Chunk(kCookedWorldChunkManifest, 1, [&] {
        return chunks.Writer().WriteBytes(text.data(), static_cast<std::streamsize>(text.size()));
    });
    return chunks.Finish(kCookedWorldChunkHash);
}

bool DecodeCookedWorld(std::span<const std::byte> bytes, WorldPartitionManifest& manifest, std::string* error)
{
    const HashedChunkFileFormat format{ .Magic = kCookedWorldFileMagic,
                                        .OldestVersion = kCookedWorldFormatVersion,
                                        .NewestVersion = kCookedWorldFormatVersion,
                                        .HashChunk = kCookedWorldChunkHash,
                                        .Subject = "cooked world",
                                        .VersionAdvice = "is not this build's (cook the world again)" };
    std::string text;
    const auto read = [&](const ChunkHeader& chunk, BinaryReader& reader) {
        if (chunk.Id != kCookedWorldChunkManifest)
            return true;
        text.resize(chunk.Size);
        return reader.ReadBytes(text.data(), static_cast<std::streamsize>(text.size()));
    };
    if (ReadHashedChunkFile(bytes, format, read, error) != HashedChunkFileRead::Read)
        return false;

    std::string wrong = text.empty() ? "it holds no manifest" : "manifest is not JSON";
    std::optional<WorldPartitionManifest> decoded;
    if (const std::optional<JsonValue> json = JsonParse(text))
        decoded = ReadWorldPartitionManifest(*json, &wrong);
    if (decoded.has_value())
    {
        manifest = std::move(*decoded);
        return true;
    }
    if (error != nullptr)
        *error = "cooked world: " + wrong;
    return false;
}
