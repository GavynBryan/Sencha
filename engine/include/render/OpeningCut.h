#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>

#include <cstdint>

// A link's opening as the mesh shaders cut it out of what lies in its plane, so that only the
// opening's own surface is drawn there. Mirrored by OpeningCut in mesh_view.glsli.
// docs/renderer/linked-views.md, "The wall an opening lies on".
struct OpeningCut
{
    Vec4 Origin;
    // An axis of the opening in xyz, and in w how far the cut reaches along it either side of the
    // origin: the half thickness along the normal, the half extents across and up.
    Vec4 NormalAndHalfThickness;
    Vec4 RightAndHalfExtent;
    Vec4 UpAndHalfExtent;
};
static_assert(sizeof(OpeningCut) == 64);

// The openings one view cuts, one bit each in RenderQueueItem::OpeningCutMask.
inline constexpr std::uint32_t kMaxOpeningCuts = 16;

[[nodiscard]] OpeningCut MakeOpeningCut(const ApertureFrame& opening);

// The rectangle an opening's surface fills: larger than the cut, so no gap shows between them.
[[nodiscard]] ApertureFrame SurfaceOverCut(const ApertureFrame& opening);

// How far apart two points computed at one place on the opening's plane may land: one from the
// wall's corners, taken to lie up to 200 m from the world's origin, and one from the opening's:
// eight float spacings at the farthest coordinate of either.
[[nodiscard]] float PositionRoundingMetres(const ApertureFrame& opening);
