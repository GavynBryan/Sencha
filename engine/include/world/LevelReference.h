#pragma once

#include <core/assets/AssetPath.h>
#include <core/assets/AssetRef.h>
#include <core/metadata/EnumSchema.h>

#include <array>
#include <cstdint>
#include <string>

enum class LevelKind : std::uint8_t
{
    Scene,
    World,
};

template<>
struct EnumSchema<LevelKind>
{
    static constexpr std::array Values = {
        EnumValue{ LevelKind::Scene, "scene", "Scene" },
        EnumValue{ LevelKind::World, "world", "World" },
    };
};

struct LevelReference
{
    LevelKind Kind = LevelKind::Scene;
    // A scene's path under its content root ("levels/hall"), or a world's under its worlds/ folder ("halls").
    std::string Name;

    friend bool operator==(const LevelReference&, const LevelReference&) = default;
};

// The cooked asset a level is loaded from.
[[nodiscard]] inline AssetRef CookedAssetOf(const LevelReference& level)
{
    if (level.Kind == LevelKind::World)
        return AssetRef{ .Type = AssetType::World, .Path = AssetPathOf("worlds/" + level.Name + ".swmap") };
    return AssetRef{ .Type = AssetType::Scene, .Path = AssetPathOf(level.Name + ".smap") };
}
