#include <spatial/arm/SpringArm.h>

#include <algorithm>
#include <cmath>

namespace
{
    // Nearer than this to where it is going it is there, or it would never arrive.
    constexpr float kThere = 0.001f;
    // An end this little past the plane is on it, whichever way the sum rounded.
    constexpr float kOnThePlane = 0.0001f;

    struct Room
    {
        float Length = 0.0f;
        bool Stopped = false;
        EntityId StoppedBy{};
        std::optional<LinkPassage> Through{};
    };

    Room RoomAlong(const PhysicsQueries& queries, std::span<const ResolvedLink> links, const LocalCollisionSets* sets,
                   const SpringArmReach& reach)
    {
        if (!(reach.Length > 0.0f))
            return {};
        if (!reach.Shape)
        {
            const LinkedRaycastHit met = RaycastThroughLinks(queries, links, sets, reach.Origin, reach.Direction,
                                                             reach.Length, reach.Filter, reach.Entry);
            return { met.Hit.Hit ? met.Hit.Distance : reach.Length, met.Hit.Hit, met.Hit.Entity, met.Through };
        }
        const LinkedSweepHit met =
            SweepShapeThroughLinks(queries, links, sets, *reach.Shape, reach.Origin, reach.Rotation, reach.Direction,
                                   reach.Length, reach.Filter, reach.Entry);
        return { met.Hit.Hit ? met.Hit.Fraction * reach.Length : reach.Length, met.Hit.Hit, met.Hit.Entity,
                 met.Through };
    }

    float ComingBackOut(float from, float to, float returnTime, float seconds)
    {
        if (!(returnTime > 0.0f) || to - from < kThere)
            return to;
        return from + (to - from) * (1.0f - std::exp(-std::max(seconds, 0.0f) / returnTime));
    }
}

SpringArmEnd SpringArm::Extend(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                               const LocalCollisionSets* sets, const SpringArmReach& reach, float seconds)
{
    const Room room = RoomAlong(queries, links, sets, reach);
    // Asked for less than it had lost, it is no shorter than it was.
    const float from = Length ? std::max(reach.Length - Lost, std::min(*Length, reach.Length)) : reach.Length;
    Length = from < room.Length ? ComingBackOut(from, room.Length, reach.ReturnTime, seconds) : room.Length;
    Lost = reach.Length - *Length;

    SpringArmEnd end{ .Rotation = reach.Rotation,
                      .Length = *Length,
                      .Stopped = room.Stopped,
                      .StoppedBy = room.StoppedBy };
    const std::optional<Side> side =
        room.Through ? std::optional(Side{ room.Through->Id, room.Through->Entered }) : std::nullopt;
    const float past = room.Through ? *Length - room.Through->Distance : 0.0f;
    if (room.Through && past > (Past == side ? kOnThePlane : RoomPastExit))
    {
        end.Position = room.Through->Exit + room.Through->ExitDirection * past;
        end.Rotation = room.Through->Mapping.Rotation * reach.Rotation;
        end.Through = room.Through;
        Past = side;
        return end;
    }
    if (past > 0.0f)
        end.Length = room.Through->Distance;
    end.Position = reach.Origin + reach.Direction * end.Length;
    Past.reset();
    return end;
}
