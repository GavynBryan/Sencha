#pragma once

#include <assets/cook/BrushGeometryCook.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <span>
#include <vector>

// A surface's cells are wide enough that this many cover its area. Those its edges cut through come on top.
inline constexpr std::size_t kMaxFluidSurfaceCells = 65536;
// The least and most metres across a cell may be.
inline constexpr float kMinFluidSurfaceCell = 0.1f;
inline constexpr float kMaxFluidSurfaceCell = 4.0f;

// How wide the cells of these faces, in a frame `toWorld` places, can be where `asked` is asked for:
// wider where that would make too many of them. 0 or less, which asks for none, is 0.
[[nodiscard]] float CellFor(std::span<const CookFace> faces, const Transform3f& toWorld, float asked);

// Whether faces cut where they were still lie on the grid once moved by `offset`.
[[nodiscard]] bool MovesByWholeCells(const Vec3d& offset, const Vec3d& up, float cell);

// Cuts the triangles of level faces into square cells `cell` metres across, so a shader can move the
// surface between their corners. The cells lie on lines fixed in the world, so surfaces set side by
// side meet corner to corner.
[[nodiscard]] std::vector<CookFace> CutIntoCells(std::vector<CookFace> faces, const Transform3f& toWorld,
                                                 const Vec3d& up, float cell);
