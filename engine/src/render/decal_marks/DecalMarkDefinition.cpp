#include <render/decal_marks/DecalMarkDefinition.h>

#include <assets/data/DataAssetCache.h>
#include <core/hash/SplitMix64.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/UnitOr.h>
#include <render/MaterialCache.h>
#include <render/decal_marks/DecalMarks.h>

#include <algorithm>
#include <cmath>
#include <utility>

static_assert(DataTypeDefinition<DecalMarkDefinition>::TypeName == kDecalMarkType);

namespace
{
// Z along `normal` and Y as near world up as that leaves it.
Quatf UprightOnSurface(const Vec3d& normal)
{
    const Vec3d upAlongSurface = Vec3d::Up() - normal * Vec3d::Up().Dot(normal);
    const Vec3d top = UnitOr(upAlongSurface, OrthonormalBasisOf(normal).first);
    return Quatf::FromBasis(top.Cross(normal), top, normal);
}

Rect2d PictureInGrid(const DecalMarkDefinition& mark, float unit)
{
    const int pictures = mark.Columns * mark.Rows;
    const int picture = std::min(static_cast<int>(unit * static_cast<float>(pictures)), pictures - 1);
    const Vec2d size(1.0f / static_cast<float>(mark.Columns), 1.0f / static_cast<float>(mark.Rows));
    return { Vec2d(static_cast<float>(picture % mark.Columns) * size.X, static_cast<float>(picture / mark.Columns) * size.Y),
             size };
}
} // namespace

std::string DecalMarkDefinition::Finish(DecalMarkDefinition& mark)
{
    return mark.SmallestSize > mark.LargestSize ? "the smallest size is above the largest" : "";
}

DecalBox DecalBoxOfMark(const DecalMarkDefinition& mark, const DecalMarkPlace& place)
{
    std::uint64_t random = place.Seed;
    const float picture = SplitMix64Unit(random);
    const float size = std::lerp(mark.SmallestSize, mark.LargestSize, SplitMix64Unit(random)) * place.Scale;
    const float roll = ToRadians(mark.RollDegrees) * (2.0f * SplitMix64Unit(random) - 1.0f);
    return { .Center = place.Point,
             .Rotation = Quatf::FromAxisAngle(place.Normal, roll) * UprightOnSurface(place.Normal),
             .Size = Vec3d(size, size, mark.Depth),
             .Picture = PictureInGrid(mark, picture) };
}

DecalMarkAnswer LeaveDecalMark(DecalMarks& marks, MaterialCache& materials, const DataAssetCache& definitions,
                               std::string_view path, const DecalMarkPlace& place)
{
    return LeaveDecalMark(marks, materials, definitions, definitions.Find(path), place);
}

DecalMarkAnswer LeaveDecalMark(DecalMarks& marks, MaterialCache& materials, const DataAssetCache& definitions,
                               DataAssetHandle definition, const DecalMarkPlace& place)
{
    const auto* mark = definitions.TryGet<DecalMarkDefinition>(definition, kDecalMarkType);
    if (mark == nullptr)
        return DecalMarkAnswer::NotAMark;
    MaterialCacheHandle handle = materials.AcquireOwned(mark->Material);
    const Material* material = materials.Get(handle.GetToken());
    if (material == nullptr || material->AlphaMode != MaterialAlphaMode::Decal)
        return DecalMarkAnswer::NotADecalMaterial;
    const bool waits = marks.Leave({ .Material = std::move(handle),
                                     .Box = DecalBoxOfMark(*mark, place),
                                     .Target = place.Target,
                                     .LifetimeSeconds = mark->LifetimeSeconds,
                                     .FadeSeconds = mark->FadeSeconds,
                                     .Priority = place.Priority });
    return waits ? DecalMarkAnswer::Queued : DecalMarkAnswer::TooManyWaiting;
}
