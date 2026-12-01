#pragma once

#include <ecs/StoragePartitionSet.h>

// A World resource the frame refreshes from streaming: the storage partitions
// of the zones a streaming focus is in. Work with more takers than budget
// serves these first. Absent or empty in a level with no focus.
struct FocusPartitions
{
    StoragePartitionSet Partitions;
};
