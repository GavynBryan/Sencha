#pragma once

#include <ecs/EntityId.h>
#include <ecs/World.h>
#include <zone/FocusSourceId.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZonePlacement.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

// The focus-following half of ZonePlacement, answered from entities a test names
// instead of from the session as LoadedLevel answers it.
class FollowedFocus
{
public:
    // `partition` outlives what this installs; a source counts while it holds a focus.
    FollowedFocus(World& world, const WorldPartitionRuntime& partition) : Partition(&partition)
    {
        world.SetResource(ZonePlacement{
            .PartitionAt = {},
            .PartitionOfFocusFollowing = {},
            .RelocateFocusFollowing = {},
            .SourceFollowing = [this](EntityId subject) { return SourceOf(subject); },
            .FocusSubjects =
                [this](std::vector<EntityId>& out) {
                    out.clear();
                    for (const auto& [source, subject] : Followed)
                        if (Partition->FocusZone(source).IsValid())
                            out.push_back(subject);
                },
            .Topology = {},
        });
    }

    FollowedFocus(const FollowedFocus&) = delete;
    FollowedFocus& operator=(const FollowedFocus&) = delete;

    void Follow(FocusSourceId source, EntityId subject)
    {
        std::erase_if(Followed, [&](const auto& entry) { return entry.first == source; });
        Followed.emplace_back(source, subject);
    }

private:
    std::optional<FocusSourceId> SourceOf(EntityId subject) const
    {
        for (const auto& [source, followed] : Followed)
            if (followed == subject && Partition->FocusZone(source).IsValid())
                return source;
        return std::nullopt;
    }

    const WorldPartitionRuntime* Partition;
    std::vector<std::pair<FocusSourceId, EntityId>> Followed;
};
