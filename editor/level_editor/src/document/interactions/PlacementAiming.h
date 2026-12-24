#pragma once

#include "document/placement/PendingPlacement.h"

#include <math/Vec.h>

struct EditorViewport;
struct ToolContext;

// Pends `subject` where the pointer lands it. False, with nothing pending, where it lands on nothing it can stand or
// lie on. What lies on a surface follows it whatever `stance` says.
bool AimPlacementAt(ToolContext& ctx, const EditorViewport& viewport, Vec2d pixel, const PlacementSubject& subject,
                    float yaw, PlacementStance stance);
