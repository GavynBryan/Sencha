#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/components/PhysicsJoint.h>
#include <zone/ContentRiskRecord.h>

#include <optional>
#include <span>
#include <vector>

class EditorDocument;
class EditorScene;

// What one end of an authored joint names. docs/physics/rigid-bodies.md, "Authored joints".
struct PlacedJointEnd
{
    const EditorScene* Scene = nullptr; // none for the world
    EntityId Entity{};
    Transform3f Pose{};

    [[nodiscard]] bool IsWorld() const { return Scene == nullptr; }
};

// Nothing when `end` names what none of `documents` hold: its zone may not be open.
[[nodiscard]] std::optional<PlacedJointEnd> FindJointEnd(std::span<const EditorDocument* const> documents,
                                                         const PersistableRef& end);

// A warning for each joint `documents` hold that the level would not make, or that a portal
// parts. A joint with an end in none of them is not judged.
void ReportJointProblems(std::span<const EditorDocument* const> documents, std::vector<ContentRiskRecord>& records);
