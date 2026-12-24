#include <world/GravityQueries.h>

#include <ecs/World.h>
#include <world/GravityFrame.h>
#include <world/GravityFrameChanges.h>

std::optional<EntityGravityAnswer> GravityQueries::OfEntity(EntityId target) const
{
    if (!Entities.IsAlive(target))
        return std::nullopt;
    const Gravity gravity = GravityOf(Entities, target);
    EntityGravityAnswer answer{ .Down = gravity.Down(),
                                .Strength = gravity.Strength,
                                .IsTheWorlds = FallsAsTheWorldDoes(Entities, target),
                                .Changed = std::nullopt };
    if (const GravityFrameChange* change = LastGravityFrameChange(Entities, target))
        answer.Changed = EntityGravityChangeAnswer{
            .Cause = change->Cause,
            .Source = change->Source.IsValid() ? std::optional(change->Source) : std::nullopt,
            .Tick = static_cast<std::int64_t>(change->Tick),
            .UpBefore = change->UpBefore,
        };
    return answer;
}
