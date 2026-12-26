#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/components/PhysicsJoint.h>
#include <zone/ContentRiskRecord.h>

#include <optional>
#include <vector>

class EditorScene;
class WorldDocument;

// What one end of an authored joint names. docs/physics/rigid-bodies.md, "Authored joints".
struct PlacedJointEnd
{
    const EditorScene* Scene = nullptr; // none for the world
    EntityId Entity{};
    Transform3f Pose{};

    [[nodiscard]] bool IsWorld() const { return Scene == nullptr; }
};

struct JointEndLookup
{
    // Nothing when `end` names what no open document holds.
    std::optional<PlacedJointEnd> End;
    // Every zone is open and none holds it: the thing was deleted.
    bool IsMissing = false;
};

// Whether a joint can name the entity: it has a collider, and is not a brush, which becomes part of the level.
[[nodiscard]] bool CanHoldJoint(const EditorScene& scene, EntityId entity);
// Whether the entity's body falls and is pushed.
[[nodiscard]] bool IsDynamicBody(const EditorScene& scene, EntityId entity);

[[nodiscard]] JointEndLookup LookUpJointEnd(WorldDocument& world, const PersistableRef& end);

// A warning for each joint the open documents hold that the level would not make, that a portal
// parts, or that has an end which is gone. A joint with an end in a zone that is not open is not judged.
void ReportJointProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records);
