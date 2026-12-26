#pragma once

#include "authoring/AnimationScenario.h"

#include <anim/AnimContentSystem.h>
#include <anim/AnimDecisionLog.h>
#include <anim/AnimRequests.h>
#include <anim/AnimSelectSystem.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// What a preview keeps of each tick it ran.

struct AnimationPreviewActionOutcome
{
    AnimationScenarioActionKind Kind = AnimationScenarioActionKind::SetFact;
    std::string Subject;
    AnimRequestResult Request;
    bool Cancelled = false;
    // Not issued: this session receives its requests from an authority.
    bool Remote = false;
    // Empty when the action applied; otherwise why not.
    std::string Problem;

    friend bool operator==(const AnimationPreviewActionOutcome&, const AnimationPreviewActionOutcome&) = default;
};

// One invocation a preview recorder accepted, as text.
struct AnimationPreviewInvocation
{
    AnimTick Tick = 0;
    std::string Verb;
    std::string Binding;
    std::string Producer;
    std::string Instigator;
    // In the verb's declared argument order.
    std::vector<std::pair<std::string, std::string>> Arguments;

    friend bool operator==(const AnimationPreviewInvocation&, const AnimationPreviewInvocation&) = default;
};

struct AnimationPreviewLayerRecord
{
    std::uint16_t Winner = kAnimNoRule;
    GameplayTagId Behavior;
    AnimLatchState Latch = AnimLatchState::None;
    std::uint16_t Row = kAnimNoContent;
    std::uint16_t Content = kAnimNoContent;
    // The content's clip, or its flow's current section's.
    std::uint16_t Clip = kAnimNoContent;
    float TimeSeconds = 0.0f;
    bool ContentComplete = false;
    AnimLayerFlow Flow;
    float Weight = 1.0f;
    // kAnimNoRule when the weight is the rig's constant.
    std::uint16_t WeightRule = kAnimNoRule;
    // One per flattened rule; empty on a request-keyed layer.
    std::vector<AnimRuleVerdict> Verdicts;
};

struct AnimationPreviewMovementRecord
{
    // Capsule centre after the tick; yaw is about +Y.
    Vec3d Position = Vec3d::Zero();
    float Yaw = 0.0f;
    // Ground displacement root motion asked for and the mover achieved.
    Vec3d Requested = Vec3d::Zero();
    Vec3d Achieved = Vec3d::Zero();
    bool Carried = false;
    bool Blocked = false;

    friend bool operator==(const AnimationPreviewMovementRecord&, const AnimationPreviewMovementRecord&) = default;
};

// Compared whole when a replay is checked against the take it came from.
struct AnimationPreviewTickRecord
{
    AnimTick Tick = 0;
    std::vector<std::uint32_t> Facts;
    bool FactsExact = false;
    std::vector<AnimRequest> Requests;
    std::vector<AnimDecisionRecord> Decisions;
    std::vector<AnimationPreviewActionOutcome> Actions;
    std::vector<AnimationPreviewLayerRecord> Layers;
    // In dispatch order.
    std::vector<AnimationPreviewInvocation> Invocations;
    // Composed local pose; empty when the rig names no loaded skeleton.
    std::vector<Transform3f> Pose;
    std::optional<AnimationPreviewMovementRecord> Movement;
};

[[nodiscard]] bool SameAnimationPreviewTick(const AnimationPreviewTickRecord& a,
                                            const AnimationPreviewTickRecord& b);
