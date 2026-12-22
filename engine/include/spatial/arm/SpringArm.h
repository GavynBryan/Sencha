#pragma once

#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/CollisionShape.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>
#include <zone/ResolvedLinks.h>

#include <optional>
#include <span>

class LocalCollisionSets;

// How far an arm is asked to reach, which way, and with what at its end (docs/spatial/spring-arm.md).
struct SpringArmReach
{
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward(); // a unit vector
    float Length = 0.0f;
    // How the end is turned at the origin. A link the arm passes turns it on.
    Quatf Rotation = Quatf::Identity();
    // What is at the end. A point when absent.
    std::optional<CollisionShape> Shape{};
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
    // Whether something keeps it from its whole length, and what: none for a body no entity owns.
    bool Stopped = false;
    EntityId StoppedBy{};
    // The link the arm passes on its way to the end.
    std::optional<LinkPassage> Through{};
};

// Finds where something held at arm's length ends up. It has no weight and moves nothing.
class SpringArm
{
public:
    // How far past an aperture there must be room before the end goes through, so that a wall close behind
    // the exit does not have it change sides back and forth.
    static constexpr float RoomPastExit = 0.01f;

    // `seconds` since the last answer. Shortens at once, and what shortened it comes back over ReturnTime; a longer
    // or shorter reach asked for is taken at once.
    SpringArmEnd Extend(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                        const LocalCollisionSets* sets, const SpringArmReach& reach, float seconds);

    // Forgets the length it had: the next answer is as long as there is room for.
    void Reset() { *this = {}; }

private:
    struct Side
    {
        LinkId Link{};
        DockSide Entered = DockSide::A;

        friend bool operator==(const Side&, const Side&) = default;
    };

    std::optional<float> Length;
    float Lost = 0.0f; // what kept the last end from its whole length, in metres
    std::optional<Side> Past; // the aperture the last end was through
};
