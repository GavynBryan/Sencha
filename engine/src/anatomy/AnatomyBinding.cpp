#include <anatomy/AnatomyBinding.h>

#include <anim/SkeletonCache.h>
#include <anim/SkeletonJointNames.h>
#include <anim/SkinningPalette.h>
#include <assets/data/DataAssetCache.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/geometry/3d/Transform3d.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <string_view>
#include <vector>

namespace
{
// One over the scale each joint has in the bind pose.
std::vector<Vec3d> UnitsPerMetreOf(const SkeletonData& skeleton)
{
    std::vector<Mat4> bind;
    BuildBindModelTransforms(skeleton, bind);
    std::vector<Vec3d> units;
    units.reserve(bind.size());
    for (const Mat4& joint : bind)
    {
        Vec3d scale = Transform3f::FromMat4(joint).Scale;
        for (int axis = 0; axis < 3; ++axis)
            scale[axis] = scale[axis] != 0.0f ? 1.0f / scale[axis] : 1.0f;
        units.push_back(scale);
    }
    return units;
}

struct Binder
{
    const SkeletonJointNames& Joints;
    const std::vector<Vec3d>& UnitsPerMetre;
    std::string_view SkeletonPath;
    const GameplayTagRegistry* Tags = nullptr;
    AnatomyBinding& Out;

    void Warn(std::string_view code, std::string field, std::string message)
    {
        // Every shape of a part may name the one region.
        if (std::ranges::find(Out.Diagnostics, message, &AnimDiagnostic::Message) != Out.Diagnostics.end())
            return;
        Out.Diagnostics.push_back({ AnimDiagnosticSeverity::Warning, std::string(code), Out.AnatomyPath,
                                    std::move(field), std::move(message) });
    }

    std::uint16_t JointOf(const AnatomyPart& part)
    {
        const SkeletonJointNames::Match found = Joints.Find(part.Bone);
        if (found.Result == SkeletonJointNames::Status::Found)
            return found.Joint;
        const bool unknown = found.Result == SkeletonJointNames::Status::Unknown;
        Warn(unknown ? "anatomy.bone_unknown" : "anatomy.bone_ambiguous", std::format("$.data.parts{{{}}}.bone", part.Name),
             std::format("{}. Until then nothing strikes '{}'.",
                         DescribeJointNameFault(found.Result, SkeletonPath, part.Bone), part.Name));
        return AnatomyBinding::kNoJoint;
    }

    GameplayTagId RegionOf(const AnatomyPart& part, const std::string& region)
    {
        if (region.empty())
            return {};
        const GameplayTagId id = Tags != nullptr ? Tags->FindTag(region) : GameplayTagId{};
        if (!id.IsValid())
            Warn("anatomy.region_unknown", std::format("$.data.parts{{{}}}.region", part.Name),
                 std::format("'{}' is not a gameplay tag this World declares, so a hit on '{}' names no region.", region,
                             part.Name));
        return id;
    }

    void Bind(const AnatomyData& anatomy)
    {
        for (const AnatomyPart& part : anatomy.Parts)
        {
            const std::uint16_t joint = JointOf(part);
            Out.Joints.push_back(joint);
            if (joint == AnatomyBinding::kNoJoint)
                continue;
            for (const AnatomyShape& shape : part.Shapes)
                Out.Shapes.push_back({ shape.Shape, joint, UnitsPerMetre[joint], RegionOf(part, shape.Region) });
        }
    }
};
} // namespace

const AnatomyBinding* AnatomyBindings::Resolve(DataAssetHandle anatomy, SkeletonHandle skeleton, const World& world)
{
    const SkeletonData* joints = Skeletons != nullptr ? Skeletons->Get(skeleton) : nullptr;
    if (Data == nullptr || joints == nullptr || !anatomy.IsValid() || Data->GetRaw(anatomy) == nullptr)
        return nullptr;

    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const std::size_t tagCount = tags != nullptr ? tags->Size() : 0;
    const std::uint64_t reloadVersion = Data->GetReloadVersion(anatomy);
    Entry& entry = Entries[{ anatomy.ToToken(), skeleton.ToToken() }];
    if (entry.Bound.Generation != 0 && entry.ReloadVersion == reloadVersion && entry.TagCount == tagCount)
        return &entry.Bound;

    entry = { .Bound = { .AnatomyPath = std::string(Data->GetName(anatomy)) }, .ReloadVersion = reloadVersion,
              .TagCount = tagCount };
    // Unique across bindings instances: a republished resource starts empty.
    static std::atomic<std::uint64_t> generations{ 0 };
    entry.Bound.Generation = ++generations;
    if (const AnatomyData* data = Data->TryGet<AnatomyData>(anatomy, kAnatomyType))
        Binder{ SkeletonJointNames(*joints), UnitsPerMetreOf(*joints), Skeletons->GetName(skeleton), tags, entry.Bound }.Bind(*data);
    else
        entry.Bound.Diagnostics.push_back({ AnimDiagnosticSeverity::Error, "anatomy.wrong_subtype", entry.Bound.AnatomyPath,
                                            {}, std::format("It is not an {}.", kAnatomyType) });
    return &entry.Bound;
}
