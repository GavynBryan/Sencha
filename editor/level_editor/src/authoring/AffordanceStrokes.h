#pragma once

#include "EditorTheme.h"
#include "authoring/EditorComponentAdapter.h"

#include <math/Quat.h>
#include <math/Vec.h>

// Strokes an adapter draws its affordances with.
void AppendLine(ViewportAffordanceOutput& output, Vec3d a, Vec3d b, Vec4 color,
                float width = EditorTheme::OverlayLinePixels);
void AppendQuad(ViewportAffordanceOutput& output, Vec3d a, Vec3d b, Vec3d c, Vec3d d, Vec4 color);
// A shaft from `from` to `to` with a head whose wings spread along `wingAxis`.
void AppendArrow(ViewportAffordanceOutput& output, Vec3d from, Vec3d to, Vec3d wingAxis, Vec4 color);
// The twelve edges of a box turned by `turn`.
void AppendBox(ViewportAffordanceOutput& output, Vec3d centre, const Quatf& turn, Vec3d halfExtents, Vec4 colour);
// Round `centre` from `from` to `to` radians, zero along `u` and a quarter turn along `v`.
void AppendArc(ViewportAffordanceOutput& output, Vec3d centre, Vec3d u, Vec3d v, float radius, float from, float to,
               Vec4 colour);
