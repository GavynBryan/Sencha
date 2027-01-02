#pragma once

#include <core/assets/ContentManifest.h>
#include <core/serialization/BinaryFormat.h>
#include <core/serialization/FourCC.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// The files of a package (docs/assets/pipeline.md, "Packages"), as what writes one and what
// reads one agree on them. A volume is one file: a header, blobs, in volume 0 the table of
// contents, and a footer.

inline constexpr BinaryHeader kPackageVolumeHeader{ .Magic = MakeFourCC('S', 'P', 'A', 'K'), .Version = 1 };

inline constexpr std::string_view kPackageExtension = ".spak";

inline constexpr std::uint64_t kMaxPackagedAssetBytes = 256ull * 1024 * 1024;

enum class PackageCodec : std::uint32_t
{
    Raw = 0,
    Zstd = 1,
    // 2 is kept for zstd in chunks that can be read apart.
};

// A blob's place in the table of contents.
struct PackageBlobId
{
    std::uint32_t Value = 0;

    auto operator<=>(const PackageBlobId&) const = default;
};

struct PackageBlob
{
    std::uint64_t Offset = 0;
    std::uint64_t StoredSize = 0;
    std::uint64_t RawSize = 0;
    std::uint64_t RawHash = 0;
    std::uint32_t Volume = 0;
    PackageCodec Codec = PackageCodec::Raw;

    bool operator==(const PackageBlob&) const = default;
};

struct PackageVolumeFooter
{
    // HashBytes64 of the table's records for this volume, so volumes of two builds are not
    // read together.
    std::uint64_t BlobsHash = 0;
    // Where the blobs end.
    std::uint64_t TableOffset = 0;
    // Zero in every volume but the first.
    std::uint64_t TableSize = 0;
    BinaryHeader Closing = kPackageVolumeHeader;
};

// Both are written as they stand in memory.
static_assert(std::has_unique_object_representations_v<PackageBlob>);
static_assert(std::has_unique_object_representations_v<PackageVolumeFooter>);

// The assets of the root that another of its packages holds. No entry has a blob.
struct PackageGroupListing
{
    std::string Group;
    std::vector<ContentManifestEntry> Entries;
};

struct PackageTable
{
    // Each names its blob by number, where a loose root's entry names a file.
    std::vector<ContentManifestEntry> Entries;
    std::vector<PackageGroupListing> OtherGroups;
    // By volume, then by offset.
    std::vector<PackageBlob> Blobs;
    // Which build of the game it was made for, when it was told.
    std::string Build;
};

// Empty when it could not be made.
[[nodiscard]] std::vector<std::byte> EncodePackageTable(const PackageTable& table);
// Checks only that the bytes are a whole table. False, with why in `error`, otherwise.
[[nodiscard]] bool DecodePackageTable(std::span<const std::byte> bytes, PackageTable& table, std::string& error);

[[nodiscard]] std::string PackageBlobKey(PackageBlobId blob);
[[nodiscard]] std::optional<PackageBlobId> PackageBlobOf(const ContentManifestEntry& entry);

[[nodiscard]] std::span<const PackageBlob> PackageVolumeBlobs(std::span<const PackageBlob> blobs, std::uint32_t volume);

// The file of a package's volume, given its first: "game.spak", "game.001.spak".
[[nodiscard]] std::filesystem::path PackageVolumeFile(const std::filesystem::path& first, std::uint32_t volume);
