#pragma once

// Internal Jolt-side header: two bodies touching through a link (docs/physics/rigid-bodies.md,
// "Contacts through a link").

#include <Jolt/Jolt.h>

#include <Jolt/Core/StaticArray.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>

class BodyGravity;

// One flat patch of contact, as found before a step. The second body's space is the one it is in; the first
// is carried there by the link.
struct LinkContactPatch
{
    // From the centre of mass, in the body's own space.
    struct Point
    {
        JPH::Vec3 OnFirst;
        JPH::Vec3 OnSecond;
    };

    JPH::Vec3 Normal = JPH::Vec3::sAxisY(); // unit length, from the first body to the second, where the second is
    JPH::StaticArray<Point, 4> Points;
    float Friction = 0.0f;
    float Restitution = 0.0f;
};

// One contact between the two real bodies, with a push along the normal and friction across it at every point, as
// the backend solves its own.
class LinkContact final : public JPH::TwoBodyConstraint
{
public:
    JPH_OVERRIDE_NEW_DELETE

    LinkContact(JPH::Body& first, JPH::Body& second, const JPH::PhysicsSystem& system, const BodyGravity& gravities);

    // Before the step of `stepSeconds` that solves it, from where the bodies are and how they move. A point near one
    // of the last step's starts with that one's impulses.
    void Update(const LinkContactPatch& patch, JPH::RMat44Arg firstToSecond, float stepSeconds);

    // Of the last step, along the normal: newton seconds.
    [[nodiscard]] float AppliedImpulse() const;
    // Whether the last step had them overlap or meet, and not merely come near.
    [[nodiscard]] bool Touched() const;
    // The middle of the patch as the last step began, and its normal, where the second body is.
    [[nodiscard]] JPH::RVec3 GetMiddle() const { return Middle; }
    [[nodiscard]] JPH::Vec3 GetNormal() const { return Normal; }

    JPH::EConstraintSubType GetSubType() const override { return JPH::EConstraintSubType::User2; }
    void NotifyShapeChanged(const JPH::BodyID& body, JPH::Vec3Arg centreMoved) override;
    void SetupVelocityConstraint(float) override {} // the backend lets no velocity be read here: see Update
    void ResetWarmStart() override;
    void WarmStartVelocityConstraint(float ratio) override;
    bool SolveVelocityConstraint(float stepSeconds) override;
    bool SolvePositionConstraint(float stepSeconds, float baumgarte) override;
    JPH::Ref<JPH::ConstraintSettings> GetConstraintSettings() const override;
    JPH::Mat44 GetConstraintToBody1Matrix() const override { return JPH::Mat44::sIdentity(); }
    JPH::Mat44 GetConstraintToBody2Matrix() const override { return JPH::Mat44::sIdentity(); }
#ifdef JPH_DEBUG_RENDERER
    void DrawConstraint(JPH::DebugRenderer*) const override {}
#endif

private:
    // Where a push acts on each body, from its centre of mass and in the space it is in.
    struct Arms
    {
        JPH::Vec3 First = JPH::Vec3::sZero();
        JPH::Vec3 Second = JPH::Vec3::sZero();
    };

    struct Placement
    {
        Arms At;
        float Gap = 0.0f; // along the normal; below zero they overlap
    };

    // A line the solver pushes the two apart along, which has a direction of its own for each of them.
    class Row
    {
    public:
        void Prepare(const LinkContact& contact, const Arms& arms, JPH::Vec3Arg direction);
        [[nodiscard]] float PartingSpeed(const LinkContact& contact) const;
        // What has to be added for them to part at `speed`.
        [[nodiscard]] float ImpulseTo(const LinkContact& contact, float speed) const;
        // False when there is nothing to do.
        bool Push(const LinkContact& contact, float impulse) const;
        void MoveApart(const LinkContact& contact, float distance) const;

    private:
        JPH::Vec3 FirstDirection = JPH::Vec3::sZero();
        JPH::Vec3 SecondDirection = JPH::Vec3::sZero();
        JPH::Vec3 FirstTurn = JPH::Vec3::sZero();
        JPH::Vec3 SecondTurn = JPH::Vec3::sZero();
        JPH::Vec3 FirstSpin = JPH::Vec3::sZero(); // what an impulse of one adds
        JPH::Vec3 SecondSpin = JPH::Vec3::sZero();
        float EffectiveMass = 0.0f;
    };

    struct Point
    {
        LinkContactPatch::Point At;
        Row NormalRow;
        Row FrictionRows[2];
        float NormalImpulse = 0.0f;
        float FrictionImpulses[2]{};
        float LeastPartingSpeed = 0.0f;
        bool Overlapped = false;
    };

    [[nodiscard]] Placement Measure(const LinkContactPatch::Point& at) const;
    [[nodiscard]] JPH::Vec3 InFirstSpace(JPH::Vec3Arg direction) const;
    [[nodiscard]] float PartingSpeedFromGravity(float stepSeconds) const;
    void TakeLastImpulses(Point& point, const Point& last, const JPH::Vec3 (&lastTangents)[2]) const;
    void PrepareRows(float stepSeconds);
    void LetCloseGap(Point& point, float closesGap, float closing);
    [[nodiscard]] float BounceSpeed(float closing, float fromGravity) const;
    bool SolveFriction(Point& point) const;

    const JPH::PhysicsSystem& System;
    const BodyGravity& Gravities;
    JPH::RMat44 FirstToSecond = JPH::RMat44::sIdentity();
    JPH::RVec3 Middle = JPH::RVec3::sZero();
    JPH::Vec3 Normal = JPH::Vec3::sAxisY();
    JPH::Vec3 Tangents[2]{ JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ() };
    float Friction = 0.0f;
    float Restitution = 0.0f;
    // How fast they closed before a step that let them only come together: what they bounce by once they touch.
    float ClosingSpeedToBounce = 0.0f;
    JPH::StaticArray<Point, 4> Points;
};
