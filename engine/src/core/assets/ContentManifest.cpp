#include <core/assets/ContentManifest.h>

#include <core/serialization/FourCC.h>
#include <core/serialization/HashedChunkFile.h>
#include <core/serialization/Serialize.h>

#include <algorithm>
#include <utility>

namespace
{
    constexpr std::uint32_t kManifestMagic = MakeFourCC('S', 'I', 'D', 'X');
    constexpr std::uint32_t kManifestVersion = 1;
    constexpr std::uint32_t kEntriesChunk = MakeFourCC('E', 'N', 'T', 'R');
    constexpr std::uint32_t kHashChunk = MakeFourCC('H', 'A', 'S', 'H');

    bool SerializeEntry(BinaryWriter& writer, const ContentManifestEntry& entry)
    {
        return Serialize(writer, entry.Path) && writer.Write(static_cast<std::uint16_t>(entry.Type))
            && writer.Write(entry.Id.Value) && writer.Write(entry.Overrides.Value)
            && writer.Write(entry.Format.Version) && writer.Write(entry.Format.Library)
            && writer.Write(entry.ContentHash) && Serialize(writer, entry.Blob)
            && Serialize(writer, entry.Data.Subtype)
            && writer.Write(static_cast<std::uint8_t>(entry.Data.Abstract));
    }

    bool DeserializeEntry(BinaryReader& reader, ContentManifestEntry& entry, std::uint32_t longest)
    {
        std::uint16_t type = 0;
        std::uint8_t isAbstract = 0;
        if (!Deserialize(reader, entry.Path, longest) || !reader.Read(type) || !reader.Read(entry.Id.Value)
            || !reader.Read(entry.Overrides.Value) || !reader.Read(entry.Format.Version)
            || !reader.Read(entry.Format.Library) || !reader.Read(entry.ContentHash)
            || !Deserialize(reader, entry.Blob, longest) || !Deserialize(reader, entry.Data.Subtype, longest)
            || !reader.Read(isAbstract))
            return false;
        entry.Type = static_cast<AssetType>(type);
        entry.Data.Abstract = isAbstract != 0;
        return true;
    }
}

std::vector<std::byte> EncodeContentManifest(std::vector<ContentManifestEntry> entries)
{
    std::ranges::sort(entries, {}, &ContentManifestEntry::Path);
    HashedChunkFileWriter chunks(kManifestMagic, kManifestVersion);
    chunks.Chunk(kEntriesChunk, 1, [&] { return SerializeArray(chunks.Writer(), entries, &SerializeEntry); });
    return chunks.Finish(kHashChunk);
}

bool DecodeContentManifest(std::span<const std::byte> bytes, std::vector<ContentManifestEntry>& entries,
                           std::string* error)
{
    entries.clear();
    const HashedChunkFileFormat format{ .Magic = kManifestMagic,
                                        .OldestVersion = kManifestVersion,
                                        .NewestVersion = kManifestVersion,
                                        .HashChunk = kHashChunk,
                                        .Subject = "content manifest",
                                        .VersionAdvice = "is not this build's (cook the content again)" };
    const auto read = [&](const ChunkHeader& chunk, BinaryReader& reader) {
        std::uint32_t count = 0;
        if (chunk.Id != kEntriesChunk)
            return true;
        if (!reader.Read(count))
            return false;
        // Grown as entries arrive: a count the chunk cannot hold allocates nothing.
        for (std::uint32_t i = 0; i < count; ++i)
            if (!DeserializeEntry(reader, entries.emplace_back(), chunk.Size))
                return false;
        return true;
    };
    if (ReadHashedChunkFile(bytes, format, read, error) == HashedChunkFileRead::Read)
        return true;
    entries.clear();
    return false;
}
