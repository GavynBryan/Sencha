#pragma once

// Internal Jolt-side header: where two bodies touch through a link, or will within the step
// (docs/physics/rigid-bodies.md, "Contacts through a link").

#include "BodyContactListener.h"
#include "LinkContact.h"

#include <physics/BodyInOpening.h>

#include <Jolt/Physics/Collision/Shape/SubShapeID.h>

#include <vector>

struct PhysicsWorldImpl;

// Two bodies at the start of a step, the first in an opening and carried through its link to where the second is.
struct LinkedPair
{
    const BodyInOpening& Opening;
    const BodyInOpening* SecondOpening; // where the second stands in one
    JPH::Body& First;
    JPH::Body& Second;
    JPH::RMat44 FirstToSecond;
    // The first's centre of mass where the link puts it. The poses below, and every point looked for, are from here.
    JPH::RVec3 Base;
    JPH::Mat44 FirstPose;
    JPH::Mat44 SecondPose;
    JPH::Vec3 FirstTravel; // over the step
    JPH::Vec3 SecondTravel;
};

[[nodiscard]] LinkedPair MakeLinkedPair(const PhysicsWorldImpl& world, const BodyInOpening& opening,
                                        const BodyInOpening* secondOpening, JPH::Body& first, JPH::Body& second,
                                        float dt);

struct FoundLinkContact
{
    LinkContactPatch Patch;
    JPH::SubShapeID FirstPart;
    JPH::SubShapeID SecondPart;
};

// Adds what it finds to `found`.
void DetectLinkContacts(const PhysicsWorldImpl& world, const LinkedPair& pair, std::vector<FoundLinkContact>& found);

// How far the body goes in a step of `dt`.
[[nodiscard]] JPH::Vec3 TravelOf(const JPH::PhysicsSystem& system, const JPH::Body& body, float dt);

// `parts` is where the second body is. Two that stand in the two ends of a link may touch behind the far plane, which
// is in front of the near one: then the contact is given there.
[[nodiscard]] ContactParts InFrontOfAPlane(const BodyInOpening& opening, ContactParts parts);
