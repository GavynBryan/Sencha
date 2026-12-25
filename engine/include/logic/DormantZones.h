#pragma once

#include <ecs/StoragePartitionSet.h>
#include <world/RuntimeWorld.h>

#include <span>

// The zones that are loaded and run no logic. What is placed in them hears nothing.
class DormantZones
{
public:
    void Apply(std::span<const ZoneResidencyChange> changes)
    {
        for (const ZoneResidencyChange& change : changes)
        {
            if (change.Kind == ZoneResidencyChangeKind::Detaching || change.Current.Logic)
                (void)Partitions.Remove(change.Partition);
            else
                (void)Partitions.Add(change.Partition);
        }
    }

    [[nodiscard]] bool Contains(StoragePartitionId partition) const { return Partitions.Contains(partition); }

private:
    StoragePartitionSet Partitions;
};
