#pragma once

#include <core/assets/AssetRef.h>
#include <math/Vec.h>

class EditorWorkspace;
struct EditorViewport;

// A material let go over a view, which leaves it the one in hand. A decal material is placed as a decal on the surface
// there; any other covers the brush face there, or every selected face when that is one of them. False, with nothing
// done, where it lands on neither.
bool DropMaterial(EditorWorkspace& workspace, const EditorViewport& viewport, Vec2d point, const AssetRef& material);
