#pragma once

#include "render/EditorLineSegment.h"

#include <math/Quat.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/WireShapes.h>

#include <span>
#include <vector>

struct DebugLine;

// World-space wire shapes for the wide-line pipeline, shared by every overlay
// and stage that outlines one.

void AppendBoxEdges(std::vector<EditorLineSegment>& segments, const Aabb3d& box, const Vec4& color, float widthPx);
void AppendBoxEdges(std::vector<EditorLineSegment>& segments, const Vec3d& centre, const Quatf& turn, const Vec3d& half,
                    const Vec4& color, float widthPx);

// Round `circle` from `from` to `to`, in radians.
void AppendArc(std::vector<EditorLineSegment>& segments, const WireCircle& circle, float from, float to,
               const Vec4& color, float widthPx, int segmentsPerTurn = kWireCircleSegments);

// Its rim, and the four lines from its point to where it is widest and narrowest.
void AppendConeEdges(std::vector<EditorLineSegment>& segments, const WireCone& cone, const Vec4& color, float widthPx);

// A capsule along the up of `turn`, its caps' centres `halfHeight` from
// `centre`; with no height, a sphere as three great circles.
void AppendCapsuleEdges(std::vector<EditorLineSegment>& segments, const Vec3d& centre, const Quatf& turn, float radius,
                        float halfHeight, const Vec4& color, float widthPx);

// A square grid on the horizontal plane through `centre`, `halfSize` from its
// middle to each side, a line every `spacing`.
void AppendFloorGrid(std::vector<EditorLineSegment>& segments, const Vec3d& centre, float halfSize, float spacing,
                     const Vec4& color, float widthPx);

// The engine's debug lines (debug/DebugLines.h, whose shapes a stage draws
// rather than drawing its own) as strokes `widthPx` wide.
void AppendDebugLines(std::vector<EditorLineSegment>& segments, std::span<const DebugLine> lines, float widthPx);
