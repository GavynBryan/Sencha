#include <world/GravityFrameChanges.h>

#include <ecs/World.h>

#include <algorithm>

void RecordGravityFrameChange(World& world, EntityId entity, const GravityFrameCause& cause, const Vec3d& upBefore)
{
    GravityFrameChanges* changes = world.TryGetResource<GravityFrameChanges>();
    if (changes == nullptr)
        changes = &world.AddResource<GravityFrameChanges>();
    std::vector<GravityFrameChange>& rows = changes->ByEntity;
    auto row = std::ranges::lower_bound(rows, entity, {}, &GravityFrameChange::Entity);
    if (row == rows.end() || row->Entity != entity)
    {
        std::erase_if(rows, [&](const GravityFrameChange& held) { return !world.IsAlive(held.Entity); });
        row = std::ranges::lower_bound(rows, entity, {}, &GravityFrameChange::Entity);
        row = rows.insert(row, GravityFrameChange{});
    }
    *row = GravityFrameChange{ .Entity = entity,
                               .Cause = std::string(cause.Name),
                               .Source = cause.Source,
                               .Tick = cause.Tick,
                               .UpBefore = upBefore };
}

const GravityFrameChange* LastGravityFrameChange(const World& world, EntityId entity)
{
    const GravityFrameChanges* changes = world.TryGetResource<GravityFrameChanges>();
    if (changes == nullptr)
        return nullptr;
    const auto row = std::ranges::lower_bound(changes->ByEntity, entity, {}, &GravityFrameChange::Entity);
    return row != changes->ByEntity.end() && row->Entity == entity ? &*row : nullptr;
}
