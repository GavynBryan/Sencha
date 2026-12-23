#include <spatial/acoustic/AcousticVolumeSystem.h>

#include <app/GameContexts.h>
#include <ecs/World.h>
#include <spatial/acoustic/ZoneAcoustics.h>

namespace
{
template <typename Component, typename PlacedQuery>
void AddAll(World& world, PlacedQuery& placed, AcousticVolumes& into)
{
    if (!world.IsRegistered<Component>() || !world.IsRegistered<Collider>() || !world.IsRegistered<WorldTransform>())
        return;
    placed.In(world).ForEachChunk([&](auto& view) {
        const auto components = view.template Read<Component>();
        const auto colliders = view.template Read<Collider>();
        const auto places = view.template Read<WorldTransform>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            into.Add(components[i], colliders[i], places[i].Value);
    });
}
} // namespace

void AcousticVolumeSystem::PostFixed(PostFixedContext& context)
{
    Update(context.Entities);
}

void AcousticVolumeSystem::Update(World& world)
{
    AcousticZones* zones = world.TryGetResource<AcousticZones>();
    if (zones == nullptr)
        zones = &world.AddResource<AcousticZones>();
    zones->Volumes.Clear();
    AddAll<AcousticRoom>(world, RoomQuery, zones->Volumes);
    AddAll<AcousticEdge>(world, EdgeQuery, zones->Volumes);
}
