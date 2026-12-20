#include <render/LightImageCasters.h>

#include <math/geometry/3d/AabbTransform.h>
#include <render/OpeningCut.h>

#include <algorithm>

namespace
{
[[nodiscard]] ApertureInterval ReachFromPlane(const Plane& plane, const Aabb3d& bounds)
{
    return BoxSupportInterval(bounds, plane.Normal * -plane.D, plane.Normal);
}

[[nodiscard]] Plane CarryPlane(const Transform3f& mapping, const Plane& plane)
{
    return Plane::FromNormalAndPoint(mapping.Rotation.RotateVector(plane.Normal),
                                     mapping.TransformPoint(plane.Normal * -plane.D));
}

// An instance holds one plane, so a half cut at another link's aperture that also reaches behind this one is cut
// at this one only. Light comes in through a cut, so the faces turned from it must block it there.
void CutWhereItReachesBehind(ShadowCasterItem& item, const Plane& front)
{
    if (ReachFromPlane(front, item.WorldBounds).Near >= 0.0f)
        return;
    item.ClipPlane = front;
    item.DoubleSided = true;
}
} // namespace

LightImageRooms MakeLightImageRooms(const ApertureFrame& near, const ApertureFrame& far, const Transform3f& mapping)
{
    const auto halfThicknessOfCut = [](const ApertureFrame& aperture) {
        return MakeOpeningCut(aperture).NormalAndHalfThickness.W;
    };
    const float clearance = std::max(halfThicknessOfCut(near), halfThicknessOfCut(far));
    return LightImageRooms{
        .Mapping = mapping,
        .FrontOfNear = Plane::FromNormalAndPoint(near.Normal, near.Origin + near.Normal * clearance),
        .FrontOfNearCarried = Plane::FromNormalAndPoint(-far.Normal, far.Origin - far.Normal * clearance),
        .FrontOfFar = Plane::FromNormalAndPoint(far.Normal, far.Origin + far.Normal * clearance),
    };
}

LightImageCasterFilter::LightImageCasterFilter(const Mat4& viewProjection, const LightImageRooms& rooms)
    : Rooms(rooms)
    , IntoLitRoom(rooms.Mapping.ToMat4())
    , SeenInLightsRoom(Frustum::FromViewProjection(viewProjection * IntoLitRoom))
    , SeenInLitRoom(Frustum::FromViewProjection(viewProjection))
{
}

bool LightImageCasterFilter::CastsFromLightsRoom(const Aabb3d& bounds) const
{
    return ReachFromPlane(Rooms.FrontOfNear, bounds).Far > 0.0f && SeenInLightsRoom.IntersectsAabb(bounds);
}

bool LightImageCasterFilter::CastsFromLitRoom(const Aabb3d& bounds) const
{
    return ReachFromPlane(Rooms.FrontOfFar, bounds).Far > 0.0f && SeenInLitRoom.IntersectsAabb(bounds);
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
            CutWhereItReachesBehind(view.Items.emplace_back(caster), Rooms.FrontOfFar);
        if (!CastsFromLightsRoom(caster.WorldBounds))
            continue;
        ShadowCasterItem& carried = view.Items.emplace_back(caster);
        carried.WorldMatrix = IntoLitRoom * caster.WorldMatrix;
        carried.WorldBounds = TransformAabb(caster.WorldBounds, IntoLitRoom);
        if (caster.ClipPlane.has_value())
            carried.ClipPlane = CarryPlane(Rooms.Mapping, *caster.ClipPlane);
        CutWhereItReachesBehind(carried, Rooms.FrontOfNearCarried);
    }
}
