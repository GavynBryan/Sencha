#pragma once

#include <core/assets/AssetId.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

//=============================================================================
// AssetType
//
// Stable tag identifying what kind of asset an AssetRef points at.
// Serialized as a string ("StaticMesh", "Material", ...) in text formats:
// scene fields, the cooked cache index, and document cook receipts. Every
// value needs a name in kAssetTypeNames below. Cooked UI packages and network
// messages carry the numbers, so a retired one is never given to another kind.
//=============================================================================
enum class AssetType : uint16_t
{
    Unknown = 0,
    StaticMesh = 1,
    Material = 2,
    Texture = 3,
    Scene = 4,
    Geometry = 5,
    Audio = 6,
    // 7 is retired.
    Skeleton = 8,
    AnimationClip = 9,
    SkinnedMesh = 10,
    Collision = 11,
    ProbeVolume = 12,
    Data = 13,
    // The authored UI pair. UiPackage is one cooked document with the markup,
    // stylesheets and resource table it needs; Font is a face the packages
    // referencing it share. See docs/ui/architecture.md.
    UiPackage = 14,
    Font = 15,
    // A zone's cooked navigation (.snav), named by its scene like its collision
    // and probe volumes.
    Navigation = 16,
    // A recording decoded as it plays, where Audio is samples (docs/audio/music.md).
    CompressedAudio = 17,
    // How sound moves through a zone (.sacoustic), named by its scene like its navigation.
    Acoustics = 18,
    // A cooked world (.swmap): its zones and the scene each loads.
    World = 19,
    // One past the last real kind, so a range check over the enum cannot go
    // stale the next time one is added. Never serialized, never a valid tag.
    Count,
};

enum class AssetSourceKind : uint16_t
{
    Unknown = 0,
    File,
    Procedural,
};

// How a member stores its asset handle. Single is one handle (e.g. a mesh);
// List is an ordered, positionally-indexed set (e.g. StaticMeshComponent's
// per-slot materials, where index binds to a mesh section). The call site
// states this so the metadata layer never names a concrete handle type.
enum class AssetArity : uint16_t
{
    Single = 0,
    List,
};

struct AssetTypeName
{
    AssetType Type = AssetType::Unknown;
    std::string_view Name;
};

inline constexpr AssetTypeName kAssetTypeNames[] = {
    { AssetType::StaticMesh, "StaticMesh" },
    { AssetType::Material, "Material" },
    { AssetType::Texture, "Texture" },
    { AssetType::Scene, "Scene" },
    { AssetType::Geometry, "Geometry" },
    { AssetType::Audio, "Audio" },
    { AssetType::Skeleton, "Skeleton" },
    { AssetType::AnimationClip, "AnimationClip" },
    { AssetType::SkinnedMesh, "SkinnedMesh" },
    { AssetType::Collision, "Collision" },
    { AssetType::ProbeVolume, "ProbeVolume" },
    { AssetType::Data, "Data" },
    { AssetType::UiPackage, "UiPackage" },
    { AssetType::Font, "Font" },
    { AssetType::Navigation, "Navigation" },
    { AssetType::CompressedAudio, "CompressedAudio" },
    { AssetType::Acoustics, "Acoustics" },
    { AssetType::World, "World" },
};

// A kind with no name would be written as "Unknown" and refused when read back, and with it the whole
// cooked index or receipt it is in. The two without one are Unknown and the retired number.
static_assert(std::size(kAssetTypeNames) + 2 == static_cast<std::size_t>(AssetType::Count));

inline std::string_view AssetTypeToString(AssetType type)
{
    for (const AssetTypeName& named : kAssetTypeNames)
        if (named.Type == type)
            return named.Name;
    return "Unknown";
}

// False for a number no kind has.
inline bool AssetTypeFromNumber(std::uint16_t number, AssetType& out)
{
    for (const AssetTypeName& named : kAssetTypeNames)
        if (static_cast<std::uint16_t>(named.Type) == number)
        {
            out = named.Type;
            return true;
        }
    return false;
}

inline bool AssetTypeFromString(std::string_view name, AssetType& out)
{
    for (const AssetTypeName& named : kAssetTypeNames)
        if (named.Name == name)
        {
            out = named.Type;
            return true;
        }
    return false;
}

inline std::string_view AssetSourceKindToString(AssetSourceKind kind)
{
    switch (kind)
    {
    case AssetSourceKind::File:       return "File";
    case AssetSourceKind::Procedural: return "Procedural";
    default:                          return "Unknown";
    }
}

// A serializable reference to an asset for authored and cooked data, never for
// runtime components. The id decides; the path is where it was last known to
// be. Either may be absent, not both (docs/assets/pipeline.md, Decision A).
struct AssetRef
{
    AssetType   Type = AssetType::Unknown;
    std::string Path = {};
    AssetId     Id = {};

    bool IsValid() const
    {
        return Type != AssetType::Unknown && (Id.IsValid() || !Path.empty());
    }

    friend bool operator==(const AssetRef&, const AssetRef&) = default;
};

// Whether two references name the same asset: by id when both carry one,
// otherwise by path. Two empty references name nothing, so never the same.
[[nodiscard]] inline bool SameAsset(const AssetRef& a, const AssetRef& b)
{
    if (a.Id.IsValid() && b.Id.IsValid())
        return a.Id == b.Id;
    return !a.Path.empty() && a.Path == b.Path;
}
