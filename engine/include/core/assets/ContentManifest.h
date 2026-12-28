#pragma once

#include <core/assets/AssetFormat.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRecord.h>
#include <core/assets/AssetRef.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The list of a content root's assets, which the cook writes and a mount reads in
// place of the root itself (docs/assets/architecture.md, "The content manifest").

inline constexpr std::string_view kContentManifestFileName = "manifest.sidx";

struct ContentManifestEntry
{
    std::string Path;
    AssetType Type = AssetType::Unknown;
    // The id the asset states. Invalid when it goes by its path's.
    AssetId Id{};
    // The asset of an earlier mount this one replaces, if it stands elsewhere there.
    AssetId Overrides{};
    AssetFormatVersion Format{};
    std::uint64_t ContentHash = 0;
    // Where the bytes are: a file's path relative to the content root, `.cooked/` and all, or
    // in a package the number of its blob.
    std::string Blob{};
    DataAssetHeader Data{};

    bool operator==(const ContentManifestEntry&) const = default;
};

// The same bytes for the same entries, in whatever order they are given.
[[nodiscard]] std::vector<std::byte> EncodeContentManifest(std::vector<ContentManifestEntry> entries);

// The entries, in the order of their paths. False, with why in `error`, when the bytes
// are not a whole manifest this build reads.
[[nodiscard]] bool DecodeContentManifest(std::span<const std::byte> bytes, std::vector<ContentManifestEntry>& entries,
                                         std::string* error);
