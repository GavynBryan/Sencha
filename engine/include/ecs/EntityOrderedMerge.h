#pragma once

#include <ecs/EntityId.h>

#include <span>

// Goes through two lists of records at once, each with one record per entity and in order of `Entity`. Calls
// removed(before) or added(now) for an entity in only one of them, and stayed(before, now) for one in both.
template <typename Record, typename Removed, typename Added, typename Stayed>
void MergeByEntity(std::span<const Record> before, std::span<const Record> now, const Removed& removed,
                   const Added& added, const Stayed& stayed)
{
    auto was = before.begin();
    auto is = now.begin();
    while (was != before.end() || is != now.end())
    {
        if (is == now.end() || (was != before.end() && was->Entity < is->Entity))
            removed(*was++);
        else if (was == before.end() || is->Entity < was->Entity)
            added(*is++);
        else
            stayed(*was++, *is++);
    }
}
