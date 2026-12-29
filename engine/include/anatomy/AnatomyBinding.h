#pragma once

#include <anatomy/AnatomyData.h>
#include <anatomy/AnatomyLimbBinding.h>
#include <anim/AnimDiagnostic.h>
#include <anim/SkeletonHandle.h>
#include <assets/data/DataAssetHandle.h>
#include <gameplay_tags/GameplayTagId.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

class DataAssetCache;
class SkeletonCache;
class World;
struct SkeletonData;

struct AnatomyBoundShape
{
    CollisionShape Shape; // in its joint, in metres
    std::uint16_t Part = 0; // of AnatomyData::Parts
    std::uint16_t Joint = 0;
    // Takes the joint's own units to metres as they are in the bind pose.
    Vec3d UnitsPerMetre = Vec3d::One();
    GameplayTagId Region{};
};

struct AnatomyBinding
{
    static constexpr std::uint16_t kNoJoint = 0xFFFF;

    std::string AnatomyPath{};
    std::vector<AnimDiagnostic> Diagnostics{};
    // One for each of AnatomyData::Parts. kNoJoint where its bone was not found.
    std::vector<std::uint16_t> Joints{};
    // Of every part whose bone was found, in the parts' order. None on a skeleton that is not the anatomy's.
    std::vector<AnatomyBoundShape> Shapes{};
    // Of every limb whose bones were all found, each after those that carry it.
    std::vector<AnatomyBoundLimb> Limbs{};
    // Another for every rebuild, never zero.
    std::uint64_t Generation = 0;
};

// One over the scale each joint has in the bind pose: what takes its own units to metres.
[[nodiscard]] std::vector<Vec3d> UnitsPerMetreOf(const SkeletonData& skeleton);

// A World resource the host publishes with its data cache and replaces with an empty one before that cache goes
// away. Unpublished, it resolves nothing.
class AnatomyBindings
{
public:
    AnatomyBindings() = default;
    AnatomyBindings(const DataAssetCache* data, const SkeletonCache* skeletons)
        : Data(data)
        , Skeletons(skeletons)
    {
    }

    // Binds again first if the asset or what the World declares changed. Null until both are loaded.
    [[nodiscard]] const AnatomyBinding* Resolve(DataAssetHandle anatomy, SkeletonHandle skeleton, const World& world);

private:
    struct Entry
    {
        AnatomyBinding Bound{};
        std::uint64_t ReloadVersion = 0;
        std::size_t TagCount = 0;
    };

    const DataAssetCache* Data = nullptr;
    const SkeletonCache* Skeletons = nullptr;
    std::map<std::pair<std::uint64_t, std::uint64_t>, Entry> Entries;
};
