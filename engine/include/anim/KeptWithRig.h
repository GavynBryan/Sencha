#pragma once

#include <anim/AnimRig.h>
#include <anim/AnimRigBinding.h>
#include <ecs/CachedQuery.h>
#include <ecs/CommandBuffer.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>

#include <cstdint>

// Keeps a component on every entity whose rig wants it, and on no other.
template <typename Kept>
class KeptWithRig
{
public:
    // A rig that is still loading, or is broken for now, says nothing about what it wants.
    template <typename WantsFn>
    void Settle(World& world, const StoragePartitionSet& partitions, AnimRigBindings& rigs, const WantsFn& wants)
    {
        CommandBuffer commands(world);
        AnimRigRunCache bound(rigs, world);
        const auto forEachBound = [&](auto& query, const auto& visit) {
            query.In(world).ForEachChunkIn(partitions, [&](auto& view) {
                const auto handles = view.template Read<AnimRig>();
                for (std::uint32_t i = 0; i < view.Count(); ++i)
                    if (const AnimBoundRig* rig = bound.Resolve(handles[i].Rig); rig != nullptr && rig->Valid)
                        visit(view.Entity(i), *rig);
            });
        };
        forEachBound(Lacking, [&](EntityId entity, const AnimBoundRig& rig) {
            if (wants(rig))
                commands.AddComponent(entity, Kept{});
        });
        forEachBound(Holding, [&](EntityId entity, const AnimBoundRig& rig) {
            if (!wants(rig))
                commands.template RemoveComponent<Kept>(entity);
        });
        // In every zone: one with no logic still keeps what its entities hold.
        Orphans.In(world).ForEachChunk([&](auto& view) {
            for (std::uint32_t i = 0; i < view.Count(); ++i)
                commands.template RemoveComponent<Kept>(view.Entity(i));
        });
        commands.Flush();
    }

private:
    CachedQuery<Query<Read<AnimRig>, Without<Kept>>> Lacking;
    CachedQuery<Query<Read<AnimRig>, With<Kept>>> Holding;
    CachedQuery<Query<Without<AnimRig>, With<Kept>>> Orphans;
};
