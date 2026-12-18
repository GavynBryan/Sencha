#pragma once

// Internal Jolt-side header, included by PhysicsWorldImpl.h: the joints that can break.

#include <physics/PhysicsConstraintTypes.h>
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <span>
#include <vector>

// Reads what each breakable joint carried in every collision step of a step. Listens
// only to a step that solves something while a breakable joint exists: a listener makes
// the backend take a full step of a world at rest.
class JointBreaker final : public JPH::PhysicsStepListener
{
public:
    void Watch(PhysicsConstraintId id, const JPH::TwoBodyConstraint& joint, const JointBreakLimits& limits,
               uint64_t userData);
    void Forget(const JPH::TwoBodyConstraint& joint);

    void BeginStep(JPH::PhysicsSystem& system);
    void EndStep(JPH::PhysicsSystem& system);
    [[nodiscard]] std::span<const BrokenConstraint> Broken() const { return BrokenInStep; }

    void OnStep(const JPH::PhysicsStepListenerContext& context) override;

private:
    struct Breakable
    {
        BrokenConstraint Report;
        const JPH::TwoBodyConstraint* Joint = nullptr;
        JointBreakLimits Limits;
        bool Solved = false; // in the collision step now running
        bool Over = false;
    };

    void ReadLoads();

    std::vector<Breakable> Breakables; // in the order made
    std::vector<BrokenConstraint> BrokenInStep;
    float CollisionStepSeconds = 0.0f; // of the one now running
    bool Listening = false;
};
