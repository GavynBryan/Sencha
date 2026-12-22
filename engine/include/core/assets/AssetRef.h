#pragma once

#include <core/assets/AssetId.h>

#include <cstdint>
#include <string>
#include <string_view>

//=============================================================================
// AssetType
//
// Stable tag identifying what kind of asset an AssetRef points at.
// Serialized as a string ("StaticMesh", "Material", ...) in text formats:
// scene fields, the cooked cache index, and document cook receipts. Every
// value needs a name in both directions below, or artifacts carrying it
// cannot be read back.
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
    Script = 7,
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
    // A zone's cooked navigation (.snav), located by the cooked-scene path
    // convention like probe volumes.
    Navigation = 16,
    // A recording decoded as it plays, where Audio is samples (docs/audio/music.md).
    CompressedAudio = 17,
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

// Listed exhaustively rather than with a default arm: a new AssetType that
// nobody names here would otherwise serialize as "Unknown" and be rejected on
// read, which fails the whole cooked index or receipt containing it. -Wswitch
// turns that into a compile-time warning instead.
inline std::string_view AssetTypeToString(AssetType type)
{
    switch (type)
    {
    case AssetType::StaticMesh: return "StaticMesh";
    case AssetType::Material: return "Material";
    case AssetType::Texture:  return "Texture";
    case AssetType::Scene:    return "Scene";
    case AssetType::Geometry: return "Geometry";
    case AssetType::Audio:    return "Audio";
    case AssetType::Script:   return "Script";
    case AssetType::Skeleton: return "Skeleton";
    case AssetType::AnimationClip: return "AnimationClip";
    case AssetType::SkinnedMesh: return "SkinnedMesh";
    case AssetType::Collision: return "Collision";
    case AssetType::ProbeVolume: return "ProbeVolume";
    case AssetType::Data: return "Data";
    case AssetType::UiPackage: return "UiPackage";
    case AssetType::Font: return "Font";
    case AssetType::Navigation: return "Navigation";
    case AssetType::CompressedAudio: return "CompressedAudio";
    case AssetType::Unknown:
    case AssetType::Count:    break;
    }
    return "Unknown";
}

inline bool AssetTypeFromString(std::string_view name, AssetType& out)
{
    if (name == "StaticMesh") { out = AssetType::StaticMesh; return true; }
    if (name == "Material") { out = AssetType::Material; return true; }
    if (name == "Texture")  { out = AssetType::Texture;  return true; }
    if (name == "Scene")    { out = AssetType::Scene;    return true; }
    if (name == "Geometry") { out = AssetType::Geometry; return true; }
    if (name == "Audio")    { out = AssetType::Audio;    return true; }
    if (name == "Script")   { out = AssetType::Script;   return true; }
    if (name == "Skeleton") { out = AssetType::Skeleton; return true; }
    if (name == "AnimationClip") { out = AssetType::AnimationClip; return true; }
    if (name == "SkinnedMesh") { out = AssetType::SkinnedMesh; return true; }
    if (name == "Collision") { out = AssetType::Collision; return true; }
    if (name == "ProbeVolume") { out = AssetType::ProbeVolume; return true; }
    if (name == "Data") { out = AssetType::Data; return true; }
    if (name == "UiPackage") { out = AssetType::UiPackage; return true; }
    if (name == "Font") { out = AssetType::Font; return true; }
    if (name == "Navigation") { out = AssetType::Navigation; return true; }
    if (name == "CompressedAudio") { out = AssetType::CompressedAudio; return true; }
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
};

// Whether two references name the same asset: by id when both carry one,
// otherwise by path. Two empty references name nothing, so never the same.
[[nodiscard]] inline bool SameAsset(const AssetRef& a, const AssetRef& b)
{
    if (a.Id.IsValid() && b.Id.IsValid())
        return a.Id == b.Id;
    return !a.Path.empty() && a.Path == b.Path;
}
