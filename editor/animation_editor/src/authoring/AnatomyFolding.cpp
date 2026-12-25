#include "authoring/AnatomyFolding.h"

#include "authoring/AnatomyMirror.h"

#include <anim/Skeleton.h>
#include <math/geometry/3d/Aabb3d.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>

namespace
{
// Two bones nearer than this share of the mesh are one part's.
constexpr float kSamePlace = 0.03f;
// Below this share of the flesh of the bones that stand together on it, a bone's own is only where they meet.
constexpr float kLeastOfItsOwn = 0.25f;
// Points of a part looked at for what it touches.
constexpr std::size_t kTouchSamples = 400;

float LengthAcross(const BoundFlesh& flesh, const FleshPoints& points)
{
    Aabb3d box = Aabb3d::Empty();
    for (const std::uint32_t point : points)
        box.ExpandToInclude(flesh.Positions[point]);
    return points.empty() ? 0.0f : (box.HalfExtent() * 2.0f).Magnitude();
}

class Folding
{
public:
    Folding(const BoundFlesh& flesh, const SkeletonData& skeleton, std::span<const Transform3f> bound,
            const AnatomyFitSettings& settings)
        : Flesh(flesh)
        , Skeleton(skeleton)
        , Bound(bound)
        , Settings(settings)
        , Size(flesh.Size())
        , Smallest(settings.SmallestPart * Size)
    {
        Bones.Of.resize(skeleton.Joints.size());
        Bones.Into.resize(skeleton.Joints.size());
        std::iota(Bones.Into.begin(), Bones.Into.end(), std::size_t{ 0 });
        for (std::uint32_t point = 0; point < flesh.Joints.size(); ++point)
            if (flesh.Joints[point] < Bones.Of.size())
                Bones.Of[flesh.Joints[point]].push_back(point);
    }

    PartFlesh Take() &&
    {
        for (std::size_t bone = 0; bone < Bones.Of.size(); ++bone)
            GatherOnto(bone);
        // A skeleton has every bone after the one it comes from.
        for (std::size_t bone = Bones.Of.size(); bone-- > 1;)
            if (!Bones.Of[bone].empty() && !IsApart(bone))
                FoldIntoSkeleton(bone);
        for (std::size_t bone = 0; bone < Bones.Of.size(); ++bone)
            if (IsSmall(bone) && !IsApart(bone))
                FoldAway(bone);
        while (PartCount() > kMostAnatomyParts)
            FoldAway(SmallestPart());
        return std::move(Bones);
    }

private:
    [[nodiscard]] bool IsApart(std::size_t bone) const
    {
        return std::ranges::find(Settings.Apart, static_cast<std::uint16_t>(bone)) != Settings.Apart.end();
    }

    [[nodiscard]] bool IsSmall(std::size_t bone) const
    {
        return !Bones.Of[bone].empty() && LengthAcross(Flesh, Bones.Of[bone]) < Smallest;
    }

    [[nodiscard]] bool AtOnePlace(std::size_t a, std::size_t b) const
    {
        return (Bound[a].Position - Bound[b].Position).Magnitude() < kSamePlace * Size;
    }

    [[nodiscard]] std::size_t PartCount() const
    {
        return Bones.Of.size() - static_cast<std::size_t>(std::ranges::count_if(Bones.Of, &FleshPoints::empty));
    }

    [[nodiscard]] std::size_t SmallestPart() const
    {
        std::size_t smallest = 0;
        auto least = std::pair(true, std::numeric_limits<float>::max());
        for (std::size_t bone = 0; bone < Bones.Of.size(); ++bone)
            if (!Bones.Of[bone].empty())
                if (const auto size = std::pair(IsApart(bone), LengthAcross(Flesh, Bones.Of[bone])); size < least)
                {
                    smallest = bone;
                    least = size;
                }
        return smallest;
    }

    // The first bones of a spine and of two legs often stand at one place, each turning on its own. Their flesh
    // goes to the bone that carries them all, unless that has a part's worth already.
    void GatherOnto(std::size_t bone)
    {
        const std::vector<std::size_t> together = StandingTogetherOn(bone);
        std::size_t flesh = 0;
        for (const std::size_t one : together)
            flesh += Bones.Of[one].size();
        if (static_cast<float>(Bones.Of[bone].size()) < kLeastOfItsOwn * static_cast<float>(flesh))
            for (const std::size_t one : together)
                Fold(one, bone);
    }

    [[nodiscard]] std::vector<std::size_t> StandingTogetherOn(std::size_t bone) const
    {
        std::vector<std::size_t> held;
        for (std::size_t other = bone + 1; other < Bones.Of.size(); ++other)
            if (Skeleton.Joints[other].ParentIndex == static_cast<std::int32_t>(bone) && !Bones.Of[other].empty()
                && !IsApart(other))
                held.push_back(other);
        std::vector<std::size_t> together;
        for (const std::size_t one : held)
            if (std::ranges::any_of(held, [&](std::size_t other) { return other != one && AtOnePlace(one, other); }))
                together.push_back(one);
        return together;
    }

    void Fold(std::size_t bone, std::size_t into)
    {
        Bones.Of[into].insert(Bones.Of[into].end(), Bones.Of[bone].begin(), Bones.Of[bone].end());
        Bones.Of[bone].clear();
        std::ranges::replace(Bones.Into, bone, into);
    }

    void FoldIntoSkeleton(std::size_t bone)
    {
        for (std::size_t other = 0; other < bone; ++other)
            if (!Bones.Of[other].empty() && AtOnePlace(bone, other))
                return Fold(bone, other);
        const std::int32_t parent = Skeleton.Joints[bone].ParentIndex;
        if (parent >= 0 && !Bones.Of[static_cast<std::size_t>(parent)].empty() && IsSmall(bone))
            Fold(bone, static_cast<std::size_t>(parent));
    }

    // What it comes from takes it in, else the main part that comes from it, else the nearest.
    void FoldAway(std::size_t bone)
    {
        const std::int32_t parent = Skeleton.Joints[bone].ParentIndex;
        if (parent >= 0)
            if (const std::size_t into = Bones.Into[static_cast<std::size_t>(parent)]; IsOther(into, bone))
                return Fold(bone, into);
        std::optional<std::size_t> into = MainPartFrom(bone);
        if (!into)
            into = NearestPart(bone);
        if (into)
            Fold(bone, *into);
    }

    [[nodiscard]] bool IsOther(std::size_t part, std::size_t bone) const
    {
        return part != bone && !Bones.Of[part].empty();
    }

    [[nodiscard]] bool ComesFrom(std::size_t part, std::size_t bone) const
    {
        const std::int32_t parent = Skeleton.Joints[part].ParentIndex;
        return parent >= 0 && Bones.Into[static_cast<std::size_t>(parent)] == bone;
    }

    // The largest, but one of a pair only where nothing else comes from it: a pelvis is no part of one leg.
    [[nodiscard]] std::optional<std::size_t> MainPartFrom(std::size_t bone) const
    {
        std::optional<std::size_t> main;
        auto most = std::pair(false, std::size_t{ 0 });
        for (std::size_t other = 0; other < Bones.Of.size(); ++other)
        {
            if (!IsOther(other, bone) || !ComesFrom(other, bone))
                continue;
            const bool alone = !OppositeJoint(Skeleton, Bound, static_cast<std::uint16_t>(other));
            if (const auto size = std::pair(alone, Bones.Of[other].size()); size > most)
            {
                main = other;
                most = size;
            }
        }
        return main;
    }

    [[nodiscard]] std::optional<std::size_t> NearestPart(std::size_t bone) const
    {
        std::optional<std::size_t> nearest;
        float gap = std::numeric_limits<float>::max();
        for (std::size_t other = 0; other < Bones.Of.size(); ++other)
            if (IsOther(other, bone))
                if (const float away = FleshGap(Flesh, Bones.Of[bone], Bones.Of[other]); away < gap)
                {
                    nearest = other;
                    gap = away;
                }
        return nearest;
    }

    const BoundFlesh& Flesh;
    const SkeletonData& Skeleton;
    std::span<const Transform3f> Bound;
    const AnatomyFitSettings& Settings;
    float Size;
    float Smallest;
    PartFlesh Bones;
};
} // namespace

PartFlesh FoldIntoParts(const BoundFlesh& flesh, const SkeletonData& skeleton, std::span<const Transform3f> bound,
                        const AnatomyFitSettings& settings)
{
    return Folding(flesh, skeleton, bound, settings).Take();
}

float FleshGap(const BoundFlesh& flesh, const FleshPoints& a, const FleshPoints& b)
{
    const std::size_t stepA = a.size() / kTouchSamples + 1;
    const std::size_t stepB = b.size() / kTouchSamples + 1;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < a.size(); i += stepA)
        for (std::size_t j = 0; j < b.size(); j += stepB)
            nearest = std::min(nearest, (flesh.Positions[a[i]] - flesh.Positions[b[j]]).SqrMagnitude());
    return nearest;
}
