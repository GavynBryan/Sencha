#pragma once

// A room for placements to land on every way up, and how close one must be to where it belongs.

#include "document/EditorScene.h"
#include "viewport/EditorViewport.h"

#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

struct RoomSurface
{
    const char* Name;
    Vec3d Normal;
    Vec3d Facing; // of an unturned placement that follows the surface
    std::vector<Vec3d> Across;
};
inline const std::vector<RoomSurface> kRoomSurfaces{
    { "floor", Vec3d::Up(), Vec3d::Forward(), { { -2.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 3.0f, 0.0f, -3.0f } } },
    { "wall", Vec3d::Backward(), Vec3d::Up(), { { 3.0f, 1.0f, -4.0f }, { 0.0f, 2.0f, -4.0f }, { -2.0f, 3.0f, -4.0f } } },
    { "ceiling", -Vec3d::Up(), Vec3d::Forward(), { { -3.0f, 4.0f, -3.0f }, { 0.0f, 4.0f, -1.0f }, { 2.0f, 4.0f, 0.0f } } },
};

// A floor at 0, a ceiling at 4 and a wall to the north, seen by a perspective view from the south.
inline void BuildRoom(EditorScene& scene, EditorViewport& view)
{
    (void)scene.CreateBrush(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(8.0f, 0.5f, 8.0f));
    (void)scene.CreateBrush(Vec3d(0.0f, 4.5f, 0.0f), Vec3d(8.0f, 0.5f, 8.0f));
    (void)scene.CreateBrush(Vec3d(0.0f, 2.0f, -4.5f), Vec3d(8.0f, 2.0f, 0.5f));
    scene.RefreshDerivedTransforms();
    view.Camera.Position = Vec3d(0.0f, 2.0f, 6.0f);
}

[[nodiscard]] inline bool SameBits(const Transform3f& a, const Transform3f& b)
{
    return std::memcmp(&a, &b, sizeof(Transform3f)) == 0;
}

inline void ExpectNear(Vec3d actual, Vec3d expected, const char* what = "")
{
    EXPECT_NEAR(actual.X, expected.X, 1e-4f) << what;
    EXPECT_NEAR(actual.Y, expected.Y, 1e-4f) << what;
    EXPECT_NEAR(actual.Z, expected.Z, 1e-4f) << what;
}
