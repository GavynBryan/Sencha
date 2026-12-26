#pragma once

// Internal Jolt-side header: answers for the bodies a character meets that stand for something else
// (docs/physics/rigid-bodies.md). An image has the speed of its body, and what is done to it reaches that body
// ("Images through a link"). The body another character carries has the speed of that one under the feet, and none
// beside them ("Characters and characters"). So has a followed body, whose blows another machine settles ("Bodies on
// a client").

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Character/CharacterVirtual.h>

#include <physics/PhysicsTypes.h>

struct PhysicsWorldImpl;

class CharacterContacts final : public JPH::CharacterContactListener
{
public:
    explicit CharacterContacts(PhysicsWorldImpl& world);

    // Before the character looks for what it touches. With nothing to tell it has no listener.
    void ListenTo(JPH::CharacterVirtual& character);
    // The character pushes from here to EndMove, which puts its weight on what it stands on.
    void BeginMove(float dt) { StepSeconds = dt; }
    void EndMove(const JPH::CharacterVirtual& character, JPH::Vec3Arg gravity);

    void OnAdjustBodyVelocity(const JPH::CharacterVirtual* character, const JPH::Body& body, JPH::Vec3& linear,
                              JPH::Vec3& angular) override;
    void OnContactAdded(const JPH::CharacterVirtual* character, const JPH::BodyID& body, const JPH::SubShapeID& part,
                        JPH::RVec3Arg point, JPH::Vec3Arg normal, JPH::CharacterContactSettings& settings) override;
    void OnContactPersisted(const JPH::CharacterVirtual* character, const JPH::BodyID& body,
                            const JPH::SubShapeID& part, JPH::RVec3Arg point, JPH::Vec3Arg normal,
                            JPH::CharacterContactSettings& settings) override;

private:
    [[nodiscard]] bool IsFollowedBesideFeet(const JPH::CharacterVirtual& character, PhysicsBodyId met) const;
    // `normal` points into the body.
    void Push(const JPH::CharacterVirtual& character, const JPH::BodyID& body, JPH::RVec3Arg point,
              JPH::Vec3Arg normal);

    PhysicsWorldImpl& World;
    float StepSeconds = 0.0f; // none between moves
};
