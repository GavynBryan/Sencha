#include <assets/package/PackageFormat.h>

#include <core/serialization/HashedChunkFile.h>
#include <core/serialization/Serialize.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <system_error>

namespace
{
    constexpr std::uint32_t kTableMagic = MakeFourCC('S', 'P', 'T', 'C');
    constexpr std::uint32_t kTableVersion = 2;
    constexpr std::uint32_t kManifestChunk = MakeFourCC('M', 'A', 'N', 'I');
    constexpr std::uint32_t kBlobsChunk = MakeFourCC('B', 'L', 'O', 'B');
    // One for each other group.
    constexpr std::uint32_t kGroupChunk = MakeFourCC('G', 'R', 'U', 'P');
    constexpr std::uint32_t kBuildChunk = MakeFourCC('B', 'I', 'L', 'D');
    constexpr std::uint32_t kHashChunk = MakeFourCC('H', 'A', 'S', 'H');

    bool WriteGroup(HashedChunkFileWriter& chunks, const PackageGroupListing& group)
    {
        const std::vector<std::byte> manifest = EncodeContentManifest(group.Entries);
        return !manifest.empty() && chunks.Chunk(kGroupChunk, 1, [&] {
            return Serialize(chunks.Writer(), group.Group) && SerializeTrivialArray(chunks.Writer(), manifest);
        });
    }

    bool ReadGroup(BinaryReader& reader, std::uint32_t size, PackageGroupListing& group)
    {
        std::vector<std::byte> manifest;
        return Deserialize(reader, group.Group, size) && DeserializeTrivialArray(reader, manifest, size)
            && DecodeContentManifest(manifest, group.Entries, nullptr);
    }
}

std::vector<std::byte> EncodePackageTable(const PackageTable& table)
{
    const std::vector<std::byte> manifest = EncodeContentManifest(table.Entries);
    if (manifest.empty())
        return {};
    HashedChunkFileWriter chunks(kTableMagic, kTableVersion);
    chunks.Chunk(kManifestChunk, 1, [&] { return SerializeTrivialArray(chunks.Writer(), manifest); });
    chunks.Chunk(kBlobsChunk, 1, [&] { return SerializeTrivialArray(chunks.Writer(), table.Blobs); });
    for (const PackageGroupListing& group : table.OtherGroups)
        if (!WriteGroup(chunks, group))
            return {};
    if (!table.Build.empty())
        chunks.Chunk(kBuildChunk, 1, [&] { return Serialize(chunks.Writer(), table.Build); });
    return chunks.Finish(kHashChunk);
}

bool DecodePackageTable(std::span<const std::byte> bytes, PackageTable& table, std::string& error)
{
    const HashedChunkFileFormat format{ .Magic = kTableMagic,
                                        .OldestVersion = kTableVersion,
                                        .NewestVersion = kTableVersion,
                                        .HashChunk = kHashChunk,
                                        .Subject = "table of contents",
                                        .VersionAdvice = "is not this build's (package the content again)" };
    table = {};
    std::vector<std::byte> manifest;
    const auto read = [&](const ChunkHeader& chunk, BinaryReader& reader) {
        if (chunk.Id == kManifestChunk)
            return DeserializeTrivialArray(reader, manifest, chunk.Size);
        if (chunk.Id == kBlobsChunk)
            return DeserializeTrivialArray(reader, table.Blobs, chunk.Size / sizeof(PackageBlob));
        if (chunk.Id == kGroupChunk)
            return ReadGroup(reader, chunk.Size, table.OtherGroups.emplace_back());
        if (chunk.Id == kBuildChunk)
            return Deserialize(reader, table.Build, chunk.Size);
        return true;
    };
    return ReadHashedChunkFile(bytes, format, read, &error) == HashedChunkFileRead::Read
        && DecodeContentManifest(manifest, table.Entries, &error);
}

std::string PackageBlobKey(PackageBlobId blob)
{
    return std::to_string(blob.Value);
}

std::optional<PackageBlobId> PackageBlobOf(const ContentManifestEntry& entry)
{
    PackageBlobId blob;
    const char* const end = entry.Blob.data() + entry.Blob.size();
    const auto [read, fault] = std::from_chars(entry.Blob.data(), end, blob.Value);
    if (fault != std::errc{} || read != end)
        return std::nullopt;
    return blob;
}

std::span<const PackageBlob> PackageVolumeBlobs(std::span<const PackageBlob> blobs, std::uint32_t volume)
{
    return std::span(std::ranges::equal_range(blobs, volume, {}, &PackageBlob::Volume));
}

std::filesystem::path PackageVolumeFile(const std::filesystem::path& first, std::uint32_t volume)
{
    if (volume == 0)
        return first;
    std::filesystem::path file = first.parent_path() / first.stem();
    file += std::format(".{:03}", volume);
    file += first.extension();
    return file;
}
