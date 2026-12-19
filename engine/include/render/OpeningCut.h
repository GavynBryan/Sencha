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
    // An axis each; w: metres either side of the origin that are cut.
    Vec4 NormalReach;
    Vec4 RightReach;
    Vec4 UpReach;
};
static_assert(sizeof(OpeningCut) == 64);

// The openings one view cuts, one bit each in RenderQueueItem::OpeningCuts.
inline constexpr std::uint32_t kMaxOpeningCuts = 16;

[[nodiscard]] OpeningCut MakeOpeningCut(const ApertureFrame& opening);

// The rectangle an opening's surface fills: larger than the cut, so no gap shows between them.
[[nodiscard]] ApertureFrame SurfaceOverCut(const ApertureFrame& opening);

// How far apart two points computed at one place on the opening's plane may land: one from the
// wall's corners, which may lie 200 m away, and one from the opening's.
[[nodiscard]] float PositionRoundingMetres(const ApertureFrame& opening);
