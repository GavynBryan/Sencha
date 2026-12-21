#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Frustum.h>
#include <math/geometry/3d/Plane.h>
#include <render/LightPassage.h>
#include <render/ShadowCasterSet.h>

// What a light carried through a link is blocked by: casters in the room it stands in, between it and the entry
// opening, and casters in the room it lights, in front of the exit one.
// docs/renderer/linked-lights.md, "What blocks an image".

// Finds the casters of one shadow view of a carried light, `viewProjection` from where the light is carried to.
class LightImageCasterFilter
{
public:
    LightImageCasterFilter(const Mat4& viewProjection, const LightPassage& passage);

    // Whether what stands in `bounds`, in either room, may cast into the view.
    [[nodiscard]] bool MayCast(const Aabb3d& bounds) const;
    // Replaces the items of `view` with the casters of `all` that may cast into it, as they stand in the lit
    // room. One reaching behind its room's opening is cut there and drawn double sided.
    void Gather(const ShadowCasterSet& all, ShadowCasterSet& view) const;

private:
    [[nodiscard]] bool CastsFromLightsRoom(const Aabb3d& bounds) const;
    [[nodiscard]] bool CastsFromLitRoom(const Aabb3d& bounds) const;

    LightPassage Passage;
    Mat4 IntoLitRoom;
    Plane EntryFrontInLitRoom;
    Frustum SeenInLightsRoom;
    Frustum SeenInLitRoom;
};
