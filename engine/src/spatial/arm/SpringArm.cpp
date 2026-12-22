#include <spatial/arm/SpringArm.h>

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kArrivalDistance = 0.001f;
    // The room an end needs past an aperture to go through, and the least with which it stays through, so that a
    // wall close behind the exit does not have it change sides back and forth.
    constexpr float kRoomToGoThrough = 0.01f;
    constexpr float kRoomToStayThrough = 0.0001f;

    float EaseTowards(float length, float target, float returnTime, float seconds)
    {
        if (!(returnTime > 0.0f) || target - length < kArrivalDistance)
            return target;
        const float shareCovered = 1.0f - std::exp(-std::max(seconds, 0.0f) / returnTime);
        return length + (target - length) * shareCovered;
    }
}

SpringArmEnd SpringArm::Extend(const PhysicsQueries& queries, std::span<const ResolvedLink> links,
                               const LocalCollisionSets* sets, const SpringArmReach& reach, float seconds)
{
    if (!(reach.Length > 0.0f))
    {
        Reset();
        return { .Position = reach.Origin, .Rotation = reach.Rotation };
    }

    const LinkedSweepHit sweep =
        SweepShapeThroughLinks(queries, links, sets, reach.Shape, reach.Origin, reach.Rotation, reach.Direction,
                               reach.Length, reach.Filter, reach.Entry);
    const float clearLength = sweep.Hit.Hit ? sweep.Hit.Fraction * reach.Length : reach.Length;

    const float askedForMore = std::max(reach.Length - LastAskedLength, 0.0f);
    const float startLength = std::min(CurrentLength + askedForMore, reach.Length);
    CurrentLength =
        startLength < clearLength ? EaseTowards(startLength, clearLength, reach.ReturnTime, seconds) : clearLength;
    LastAskedLength = reach.Length;

    if (sweep.Through)
    {
        const LinkPassage& passage = *sweep.Through;
        const EnteredAperture aperture{ passage.Id, passage.Entered };
        const float pastExit = CurrentLength - passage.Distance;
        if (pastExit > (LastPassed == aperture ? kRoomToStayThrough : kRoomToGoThrough))
        {
            LastPassed = aperture;
            return { .Position = passage.Exit + passage.ExitDirection * pastExit,
                     .Rotation = passage.Mapping.Rotation * reach.Rotation,
                     .Length = CurrentLength,
                     .Through = passage };
        }
    }
    LastPassed.reset();
    // CurrentLength goes on past an aperture the end waits in front of, or it would never get through.
    const float heldLength = sweep.Through ? std::min(CurrentLength, sweep.Through->Distance) : CurrentLength;
    return { .Position = reach.Origin + reach.Direction * heldLength,
             .Rotation = reach.Rotation,
             .Length = heldLength };
}
