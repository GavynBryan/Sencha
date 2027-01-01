#include <spline/SplineFollowVerbs.h>

#include <ecs/World.h>
#include <spline/Spline.h>
#include <spline/SplineJourney.h>

const SplineFollower* SplineFollowOperations::Travelling(EntityId entity) const
{
    const World& reader = *Entities;
    const SplineFollower* follower = reader.TryGetIfRegistered<SplineFollower>(entity);
    const CubicSpline* curve = follower != nullptr ? SplineCurveOf(reader, ResolvePersistableRef(reader, follower->Spline)) : nullptr;
    return curve != nullptr && curve->Length() > 0.0 ? follower : nullptr;
}

VerbRefusal<SplineFollowRefusal> SplineFollowOperations::GoToStop(EntityId entity, std::string_view stop)
{
    const SplineFollower* follower = Travelling(entity);
    if (follower == nullptr)
        return SplineFollowRefusal::NoSpline;
    if (!FindSplineStop(SplineStopsOf(*Entities, ResolvePersistableRef(*Entities, follower->Spline)), stop))
        return SplineFollowRefusal::NoSuchStop;
    Entities->TryGet<SplineFollower>(entity)->GoingTo = stop;
    return SplineFollowRefusal::None;
}

VerbRefusal<SplineFollowRefusal> SplineFollowOperations::Start(EntityId entity, std::optional<bool> backwards)
{
    if (Travelling(entity) == nullptr)
        return SplineFollowRefusal::NoSpline;
    SplineFollower& follower = *Entities->TryGet<SplineFollower>(entity);
    follower.Moving = true;
    follower.GoingTo = {};
    follower.WaitLeft = 0.0f;
    follower.Backwards = backwards.value_or(follower.Backwards);
    return SplineFollowRefusal::None;
}

VerbRefusal<SplineFollowRefusal> SplineFollowOperations::Halt(EntityId entity)
{
    if (Travelling(entity) == nullptr)
        return SplineFollowRefusal::NoSpline;
    SplineFollower& follower = *Entities->TryGet<SplineFollower>(entity);
    follower.Moving = false;
    follower.GoingTo = {};
    return SplineFollowRefusal::None;
}

std::optional<std::string> SplineFollowOperations::Stop(EntityId entity) const
{
    const SplineFollower* follower = Travelling(entity);
    if (follower == nullptr)
        return std::nullopt;
    if (follower->CurrentSpeed != 0.0f)
        return std::string();
    const EntityId spline = ResolvePersistableRef(*Entities, follower->Spline);
    const CubicSpline& curve = *SplineCurveOf(*Entities, spline);
    const std::optional<std::size_t> stop = StopAt({ .Length = curve.Length(),
                                                     .Closed = curve.IsClosed(),
                                                     .Stops = SplineStopStoreOf(*Entities).PlacesOf(*Entities, spline) },
                                                   follower->Distance);
    return stop ? SplineStopsOf(*Entities, spline)[*stop].Key : std::string();
}

std::optional<double> SplineFollowOperations::Distance(EntityId entity) const
{
    const SplineFollower* follower = Travelling(entity);
    return follower != nullptr ? std::optional(follower->Distance) : std::nullopt;
}
