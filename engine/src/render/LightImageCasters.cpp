#include <render/LightImageCasters.h>

#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/ApertureFrame.h>

namespace
{
[[nodiscard]] ApertureInterval ReachAlongPlaneNormal(const Plane& plane, const Aabb3d& bounds)
{
    return BoxSupportInterval(bounds, plane.Normal * -plane.D, plane.Normal);
}

[[nodiscard]] bool AnyPartInFront(const Plane& plane, const Aabb3d& bounds)
{
    return ReachAlongPlaneNormal(plane, bounds).Far > 0.0f;
}

[[nodiscard]] bool AllInFront(const Plane& plane, const Aabb3d& bounds)
{
    return ReachAlongPlaneNormal(plane, bounds).Near >= 0.0f;
}

[[nodiscard]] Plane CarryPlane(const Transform3f& mapping, const Plane& plane)
{
    return Plane::FromNormalAndPoint(mapping.Rotation.RotateVector(plane.Normal),
                                     mapping.TransformPoint(plane.Normal * -plane.D));
}

// An instance holds one plane, so a half cut at another link's opening that also reaches behind this one is cut at
// this one only. Light comes in through a cut, so the faces turned from it must block it there.
void CutDoubleSidedWhereItReachesBehind(ShadowCasterItem& item, const Plane& front)
{
    if (AllInFront(front, item.WorldBounds))
        return;
    item.ClipPlane = front;
    item.DoubleSided = true;
}
} // namespace

LightImageCasterFilter::LightImageCasterFilter(const Mat4& viewProjection, const LightPassage& passage)
    : Passage(passage)
    , IntoLitRoom(passage.LightsRoomToLitRoom.ToMat4())
    , EntryFrontInLitRoom(CarryPlane(passage.LightsRoomToLitRoom, passage.EntryFrontInLightsRoom))
    , SeenInLightsRoom(Frustum::FromViewProjection(viewProjection * IntoLitRoom))
    , SeenInLitRoom(Frustum::FromViewProjection(viewProjection))
{
}

bool LightImageCasterFilter::CastsFromLightsRoom(const Aabb3d& bounds) const
{
    return AnyPartInFront(Passage.EntryFrontInLightsRoom, bounds) && SeenInLightsRoom.IntersectsAabb(bounds);
}

bool LightImageCasterFilter::CastsFromLitRoom(const Aabb3d& bounds) const
{
    return AnyPartInFront(Passage.ExitFrontInLitRoom, bounds) && SeenInLitRoom.IntersectsAabb(bounds);
}

bool LightImageCasterFilter::MayCast(const Aabb3d& bounds) const
{
    return CastsFromLightsRoom(bounds) || CastsFromLitRoom(bounds);
}

void LightImageCasterFilter::Gather(const ShadowCasterSet& all, ShadowCasterSet& view) const
{
    view.Reset();
    for (const ShadowCasterItem& caster : all.Items)
    {
        if (CastsFromLitRoom(caster.WorldBounds))
            CutDoubleSidedWhereItReachesBehind(view.Items.emplace_back(caster), Passage.ExitFrontInLitRoom);
        if (!CastsFromLightsRoom(caster.WorldBounds))
            continue;
        ShadowCasterItem& carried = view.Items.emplace_back(caster);
        carried.WorldMatrix = IntoLitRoom * caster.WorldMatrix;
        carried.WorldBounds = TransformAabb(caster.WorldBounds, IntoLitRoom);
        if (caster.ClipPlane.has_value())
            carried.ClipPlane = CarryPlane(Passage.LightsRoomToLitRoom, *caster.ClipPlane);
        CutDoubleSidedWhereItReachesBehind(carried, EntryFrontInLitRoom);
    }
}
