#pragma once

// Internal Jolt-side header: passes on what a character does to the image of a body to the body itself
// (docs/physics/rigid-bodies.md, "Images through a link"). The backend pushes nothing but a dynamic body.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Character/CharacterVirtual.h>

struct BodyInOpening;
struct PhysicsWorldImpl;

class LinkImageContacts final : public JPH::CharacterContactListener
{
public:
    explicit LinkImageContacts(PhysicsWorldImpl& world);

    // Before the character looks for what it touches. With no image in the world it has no listener.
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
    // `normal` points into the body.
    void Push(const JPH::CharacterVirtual& character, const JPH::BodyID& body, JPH::RVec3Arg point,
              JPH::Vec3Arg normal);
    void ApplyThroughLink(const BodyInOpening& source, JPH::Vec3Arg impulse, JPH::RVec3Arg point);

    PhysicsWorldImpl& World;
    float StepSeconds = 0.0f; // none between moves
};
