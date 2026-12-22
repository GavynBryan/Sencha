#pragma once

// Internal Jolt-side header, included by PhysicsWorldImpl.h: the driven poses, and what moves
// them toward their targets within a step.

#include "JointBreaker.h"

#include <physics/PhysicsConstraintTypes.h>
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <memory>
#include <vector>

struct AnchorFree
{
    const JPH::BodyInterface* Bodies = nullptr;
    void operator()(JPH::Body* anchor) const { Bodies->DestroyBodyWithoutID(anchor); }
};

// A follower joined by motors to an anchor that moves as the target does. The anchor is a body
// the simulation was never given, so it is in no query, contact, count or limit on bodies, and
// nothing moves it but the driver.
struct DrivenPose
{
    PhysicsBodyId Follower;
    BodyTransform FollowerLocalFrame;
    PoseDriveResponse LinearResponse = PoseDriveResponse::Locked;
    PoseDriveResponse AngularResponse = PoseDriveResponse::Locked;
    float MaxForce = 0.0f;
    float MaxTorque = 0.0f;
    float LinearReachPerSpeed = 0.0f; // of a spring response; see ReachPerSpeed
    float AngularReachPerSpeed = 0.0f;
    uint64_t UserData = 0;
    bool TargetFollowsThroughLinks = false;

    std::unique_ptr<JPH::Body, AnchorFree> Anchor{};
    JPH::Ref<JPH::SixDOFConstraint> Backend{};

    DrivenPoseTarget Target{};
    bool Refreshed = false; // set by SetDrivenPoseTarget, cleared by Step

    PhysicsConstraintTelemetry Telemetry{};
};

// Sets every anchor moving at the start of each collision step. A locked response is a motor that
// matches the velocity which reaches the target by the end of the step, so the follower never
// arrives with speed left over; a spring response is a motor with the spring's own settings.
class PoseDriver final : public JPH::PhysicsStepListener
{
public:
    // Fills in the anchor and the backend. `driven` has to have its responses and frame.
    static void Realize(DrivenPose& driven, const DrivenPoseConstraintDesc& desc, JPH::Body& follower,
                        const JPH::BodyInterface& bodies);

    void Drive(DrivenPose& driven) { Driven.push_back(&driven); }
    // Before the loads of the same step are listened for, and after.
    void BeginStep(JPH::PhysicsSystem& system, float dt);
    void EndStep(JPH::PhysicsSystem& system, const JointBreaker& loads);

    void OnStep(const JPH::PhysicsStepListenerContext& context) override;

    // From PhysicsWorldConfig (see its comment on tunneling).
    float MaxClosingSpeed = 50.0f;
    float MaxClosingAngularSpeed = 30.0f;

private:
    // For the next `seconds` of the step.
    void Aim(DrivenPose& driven, float seconds) const;

    std::vector<DrivenPose*> Driven;
    float StepSeconds = 0.0f;
    float Elapsed = 0.0f;
};
