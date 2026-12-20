#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Frustum.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/ShadowCasterSet.h>

// What a light carried through a link is blocked by: casters in the room it stands in, between it and the near
// aperture, and casters in the room it lights, in front of the far one.
// docs/renderer/linked-lights.md, "What blocks an image".

// Each room's casters are kept only in front of its own aperture, less the slab a wall the aperture lies on is
// cut at (OpeningCut), so such a wall never shadows its own opening.
struct LightImageRooms
{
    // From the light's room into the lit one.
    Transform3f Mapping{};
    // In the light's room, and the same plane carried into the lit one.
    Plane FrontOfNear{};
    Plane FrontOfNearCarried{};
    Plane FrontOfFar{};
};

[[nodiscard]] LightImageRooms MakeLightImageRooms(const ApertureFrame& near, const ApertureFrame& far,
                                                  const Transform3f& mapping);

// Finds the casters of one shadow view of a carried light, `viewProjection` from where the light is carried to.
class LightImageCasterFilter
{
public:
    LightImageCasterFilter(const Mat4& viewProjection, const LightImageRooms& rooms);

    // Whether what stands in `bounds`, in either room, may cast into the view.
    [[nodiscard]] bool MayCast(const Aabb3d& bounds) const;
    // Replaces the items of `view` with the casters of `all` that may cast into it, as they stand in the lit
    // room. One reaching behind its room's aperture is cut there.
    void Gather(const ShadowCasterSet& all, ShadowCasterSet& view) const;

private:
    [[nodiscard]] bool CastsFromLightsRoom(const Aabb3d& bounds) const;
    [[nodiscard]] bool CastsFromLitRoom(const Aabb3d& bounds) const;

    LightImageRooms Rooms;
    Mat4 IntoLitRoom;
    Frustum SeenInLightsRoom;
    Frustum SeenInLitRoom;
};
