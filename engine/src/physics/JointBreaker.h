#pragma once

// Internal Jolt-side header, included by PhysicsWorldImpl.h: what joints carry, and the joints
// that can break.

#include <physics/PhysicsConstraintTypes.h>
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstddef>
#include <span>
#include <unordered_map>
#include <vector>

// Newtons and newton metres, or those for a time: what a joint applied over it.
struct JointLoad
{
    float Force = 0.0f;
    float Torque = 0.0f;
};

// Reads what each watched joint carried in every collision step of a step. Listens
// only to a step that solves something while a watched joint exists: a listener makes
// the backend take a full step of a world at rest.
class JointBreaker final : public JPH::PhysicsStepListener
{
public:
    void Watch(PhysicsConstraintId id, const JPH::TwoBodyConstraint& joint, const JointBreakLimits& limits,
               uint64_t userData);
    // A joint that cannot break, for LoadOf.
    void Measure(const JPH::TwoBodyConstraint& joint);
    void Forget(const JPH::TwoBodyConstraint& joint);

    void BeginStep(JPH::PhysicsSystem& system);
    void EndStep(JPH::PhysicsSystem& system);
    [[nodiscard]] std::span<const BrokenConstraint> Broken() const { return BrokenInStep; }
    // What a watched joint carried over the last step. Zero for any other.
    [[nodiscard]] JointLoad LoadOf(const JPH::TwoBodyConstraint& joint) const;

    void OnStep(const JPH::PhysicsStepListenerContext& context) override;

private:
    struct Watched
    {
        BrokenConstraint Report{};
        const JPH::TwoBodyConstraint* Joint = nullptr;
        JointBreakLimits Limits{};
        JointLoad Impulse{}; // summed over the step
        bool Solved = false;
        bool Over = false;
    };

    void Add(Watched watched);
    void ReadLoads();

    std::vector<Watched> Joints;
    // Where each joint is in `Joints`.
    std::unordered_map<const JPH::TwoBodyConstraint*, std::size_t> Places;
    std::vector<BrokenConstraint> BrokenInStep;
    float CollisionStepSeconds = 0.0f;
    float StepSeconds = 0.0f;
    bool Listening = false;
};
