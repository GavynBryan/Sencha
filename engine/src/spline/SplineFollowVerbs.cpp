#include <spline/SplineFollowVerbs.h>

#include <ecs/World.h>
#include <spline/Spline.h>
#include <spline/SplineJourney.h>

const SplineFollower* SplineFollowOperations::Travelling(EntityId entity) const
{
    const World& reader = *Entities;
    const SplineFollower* follower = reader.TryGetIfRegistered<SplineFollower>(entity);
    const bool canTravel =
        follower != nullptr && SplineRouteOf(*Entities, ResolvePersistableRef(reader, follower->Spline), follower->AtEnd).has_value();
    return canTravel ? follower : nullptr;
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

std::optional<bool> SplineFollowOperations::IsAtStop(EntityId entity, std::string_view name) const
{
    const SplineFollower* follower = Travelling(entity);
    if (follower == nullptr)
        return std::nullopt;
    const EntityId spline = ResolvePersistableRef(*Entities, follower->Spline);
    const std::optional<std::size_t> stop = FindSplineStop(SplineStopsOf(*Entities, spline), name);
    if (!stop || follower->CurrentSpeed != 0.0f)
        return false;
    return IsAt(*SplineRouteOf(*Entities, spline, follower->AtEnd), follower->Distance, *stop);
}

std::optional<double> SplineFollowOperations::Distance(EntityId entity) const
{
    const SplineFollower* follower = Travelling(entity);
    return follower != nullptr ? std::optional(follower->Distance) : std::nullopt;
}
