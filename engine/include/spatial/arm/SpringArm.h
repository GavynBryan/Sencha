#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/CollisionShape.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>
#include <zone/ResolvedLinks.h>

#include <optional>
#include <span>

class LocalCollisionSets;

// How far an arm is asked to reach, which way, and what it holds at its end (docs/spatial/spring-arm.md).
struct SpringArmReach
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward(); // a unit vector
    float Length = 0.0f;
    // How the end is turned at the origin. A link the arm passes turns it on.
    Quatf Rotation = Quatf::Identity();
    CollisionShape Shape{};
    PhysicsQueryFilter Filter{};
    LinkEntry Entry = LinkEntry::Travel;
    // Seconds in which it covers about two thirds of the way back out. At once when zero.
    float ReturnTime = 0.0f;
};

struct SpringArmEnd
{
    // In the space the end lies in: past `Through` when that is set.
    Vec3d Position = Vec3d::Zero();
    Quatf Rotation = Quatf::Identity();
    float Length = 0.0f;
    std::optional<LinkPassage> Through{};
};

// Finds where something held at arm's length ends up. It has no weight and moves nothing.
class SpringArm
{
public:
    // `seconds` since the last answer. An obstacle shortens it at once, and what that took comes back over
    // ReturnTime. A longer or shorter reach asked for is taken at once.
    SpringArmEnd Extend(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                        const LocalCollisionSets* sets, const SpringArmReach& reach, float seconds);

    // Forgets the last answer: the next is as long as there is room for.
    void Reset() { *this = {}; }

private:
    struct EnteredAperture
    {
        LinkId Link{};
        DockSide Side = DockSide::A;

        friend bool operator==(const EnteredAperture&, const EnteredAperture&) = default;
    };

    float CurrentLength = 0.0f;
    float LastAskedLength = 0.0f;
    std::optional<EnteredAperture> LastPassed;
};
