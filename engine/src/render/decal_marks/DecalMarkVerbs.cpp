#include <render/decal_marks/DecalMarkVerbs.h>

#include <core/assets/AssetRef.h>
#include <core/hash/Fnv1a.h>
#include <math/IsFinite.h>

#include <cmath>

namespace
{
std::uint64_t SeedOfPoint(const Vec3d& point)
{
    std::uint64_t seed = kFnv1aOffsetBasis;
    HashFnv1aValue(seed, point);
    return seed;
}
} // namespace

VerbRefusal<DecalMarkAnswer> DecalMarkOperations::Place(AuthoredDataRef mark, Vec3d point, Vec3d normal,
                                                        std::optional<EntityId> target, std::int64_t seed, float scale)
{
    if (!IsFinite(point) || !IsFinite(normal) || normal.SqrMagnitude() == 0.0f || !std::isfinite(scale) || scale <= 0.0f)
        return VerbAdmission::InvalidArguments;
    const DecalMarkPlace place{ .Point = point,
                                .Normal = normal.Normalized(),
                                .Target = target.value_or(EntityId{}),
                                .Seed = seed != 0 ? static_cast<std::uint64_t>(seed) : SeedOfPoint(point), // alike on every machine
                                .Scale = scale };
    return LeaveDecalMark(*Marks, *Materials, *Definitions, mark.Reference->Path, place);
}
