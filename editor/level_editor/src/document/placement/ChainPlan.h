#pragma once

#include "scene_source/SceneSourceDocument.h"

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/components/PhysicsJoint.h>

#include <numbers>
#include <string>
#include <vector>

class EditorDocument;
struct PlacementLanding;

// A chain is link prefabs held to each other by joints. docs/editor/level-design.md, "Chains and ropes".

// Past this the joints open up when a heavy weight swings. docs/physics/rigid-bodies.md
// has the measurement.
inline constexpr int kMostSteadyLinks = 20;

// What a link prefab's collider says about a chain of it. Everything is in the prefab's own space.
struct ChainLink
{
    SceneElementPath Body = {}; // the entity a joint names
    Transform3f BodyPose = Transform3f::Identity();
    Vec3d Middle = Vec3d::Zero();
    Vec3d Axis = Vec3d::Up(); // runs along the chain, toward its anchor
    float Length = 0.0f;
    float Spacing = 0.0f; // from one link's middle to the next: round ends share a centre, flat ends touch
};

struct ChainLinkReading
{
    ChainLink Link = {};
    std::string Refusal = {}; // why the prefab is no link; empty when it is one
};

[[nodiscard]] ChainLinkReading ReadChainLink(const std::string& prefab, const EditorDocument& document);

struct ChainSettings
{
    float Length = 2.0f;
    float Spacing = 0.0f; // zero takes the link's own
    bool TurnsEveryOther = false;
    JointKind Kind = JointKind::Ball;
    float Lean = std::numbers::pi_v<float> / 4.0f;
    float Grip = 0.0f; // newton metres, of each joint
    bool IsTied = true;
};

struct ChainEnd
{
    Vec3d Point = Vec3d::Zero();
    PersistentEntityId Body{}; // none is the world
    bool IsHeld = false;
    bool CanMove = false;
};

// What a chain end at `landing` is held by: a body it can name, else the level it landed on.
[[nodiscard]] ChainEnd ReadChainEnd(const EditorDocument& document, const PlacementLanding& landing);

struct ChainPlan
{
    ChainLink Link = {};
    ChainSettings Settings = {};
    ChainEnd From = {}; // always held
    ChainEnd To = {};
    std::vector<Transform3f> Links = {}; // each prefab's placement, from the anchor on
    std::vector<Vec3d> Joints = {};      // one before each link, and one after the last when the far end is held
    Quatf JointTurn = Quatf::Identity(); // up runs along the chain, toward the anchor
    std::string Refusal = {}; // why it cannot be laid, with no links then; empty when it is

    [[nodiscard]] bool IsHeldStill() const { return To.IsHeld && !From.CanMove && !To.CanMove; }
    // Two ends that cannot move cannot stretch what is between them.
    [[nodiscard]] bool HasTie() const { return Settings.IsTied && !IsHeldStill(); }
};

// Lays `link`s tip to tip from one end to the other, drawn together a little where the spacing
// does not go into the length.
[[nodiscard]] ChainPlan PlanChain(const ChainLink& link, const ChainSettings& settings, const ChainEnd& from,
                                  const ChainEnd& to);
