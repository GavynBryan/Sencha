#pragma once

#include <ecs/World.h>
#include <net/ClientPrediction.h>
#include <net/ReplicationLayout.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstring>
#include <span>

// Copies one machine's pawn state into a prediction's shadow, the way a
// snapshot carrying that state would: every component the table calls
// predicted, so this cannot fall behind the set the runtime uses.
inline void ShadowPawn(ClientPrediction& prediction, const ReplicationLayout& layout, const World& world,
                       EntityId pawn)
{
    for (const ReplicatedComponent& component : layout.Components())
    {
        if (!component.Predicted)
            continue;

        const ComponentId column = world.GetComponentIdByType(component.Type);
        if (!world.HasComponent(pawn, column))
            continue;

        const std::span<std::byte> bytes = prediction.AuthoritativeBytes(component.Type);
        ASSERT_EQ(bytes.size(), component.Size);
        std::memcpy(bytes.data(), world.GetComponentRaw(pawn, column), component.Size);
        prediction.MarkSeen(component.Type);
    }
}
