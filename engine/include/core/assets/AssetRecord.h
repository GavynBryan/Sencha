#pragma once

#include <core/assets/AssetContent.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>

#include <compare>
#include <cstdint>
#include <memory>
#include <string>

// Where a mount stands among the mounts: the later of two that hold one asset
// is the one read.
struct ContentMountId
{
    std::uint32_t Value = 0;

    auto operator<=>(const ContentMountId&) const = default;
};

// What is registered outside every mount; every mount is read over it.
inline constexpr ContentMountId kNoMount{};

inline constexpr std::uint32_t kMaxContentMounts = 256;

// What a data asset says of itself before anything loads it. Empty for any other kind.
struct DataAssetHeader
{
    std::string Subtype{};
    bool Abstract = false;

    bool operator==(const DataAssetHeader&) const = default;
};

struct AssetRecord
{
    AssetType Type = AssetType::Unknown;
    AssetSourceKind SourceKind = AssetSourceKind::Unknown;

    std::string Path{};
    std::shared_ptr<const IAssetContent> Content{};

    // Stable identity (docs/assets/pipeline.md, Decision A). Whoever registers the
    // record sets the id the asset states; where an earlier mount holds the path, that
    // mount's id is used instead.
    AssetId Id{};
    // Set by the registry: what Id was before it replaced it.
    AssetId StatedId{};

    uint64_t ContentHash = 0;
    // Set by the registry: how often Content has been noted to read differently.
    std::uint32_t ContentRevision = 0;

    ContentMountId Mount = kNoMount;
    // The asset of an earlier mount this one replaces, wherever that asset stands
    // when this registers. One not registered by then is not replaced.
    AssetId Overrides{};
    DataAssetHeader Data{};
};
