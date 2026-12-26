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
    constexpr std::uint32_t kTableVersion = 1;
    constexpr std::uint32_t kManifestChunk = MakeFourCC('M', 'A', 'N', 'I');
    constexpr std::uint32_t kBlobsChunk = MakeFourCC('B', 'L', 'O', 'B');
    constexpr std::uint32_t kHashChunk = MakeFourCC('H', 'A', 'S', 'H');
}

std::vector<std::byte> EncodePackageTable(const PackageTable& table)
{
    const std::vector<std::byte> manifest = EncodeContentManifest(table.Entries);
    if (manifest.empty())
        return {};
    HashedChunkFileWriter chunks(kTableMagic, kTableVersion);
    chunks.Chunk(kManifestChunk, 1, [&] { return SerializeTrivialArray(chunks.Writer(), manifest); });
    chunks.Chunk(kBlobsChunk, 1, [&] { return SerializeTrivialArray(chunks.Writer(), table.Blobs); });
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
    std::vector<std::byte> manifest;
    const auto read = [&](const ChunkHeader& chunk, BinaryReader& reader) {
        if (chunk.Id == kManifestChunk)
            return DeserializeTrivialArray(reader, manifest, chunk.Size);
        if (chunk.Id == kBlobsChunk)
            return DeserializeTrivialArray(reader, table.Blobs, chunk.Size / sizeof(PackageBlob));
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
