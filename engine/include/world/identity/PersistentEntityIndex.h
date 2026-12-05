#pragma once

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

//=============================================================================
// PersistentEntityIndex
//
// World resource mapping persistent entity identities to live generational
// handles. ComponentTraits<PersistentIdComponent> maintains it as identified
// entities are created and destroyed, so its contents are exactly the live
// identified set — a resolved handle needs no separate liveness check until
// the next structural flush. Worlds without this resource (editor documents)
// skip maintenance entirely.
//
// Two live entities with one id is a content defect the cook rejects; if it
// reaches runtime anyway, the first registration wins and the collision is
// counted for diagnostics.
//=============================================================================
class PersistentEntityIndex
{
public:
    bool Register(PersistentEntityId id, EntityId entity, StoragePartitionId partition)
    {
        const auto [it, inserted] = Entries_.try_emplace(id, entity);
        if (!inserted)
            ++Collisions_;
        NoteChanged(partition);
        return inserted;
    }

    void Unregister(PersistentEntityId id, EntityId entity, StoragePartitionId partition)
    {
        const auto it = Entries_.find(id);
        // Match on the handle so unregistering a collision loser cannot evict
        // the winner's entry.
        if (it != Entries_.end() && it->second == entity)
            Entries_.erase(it);
        NoteChanged(partition);
    }

    // An identified entity changed storage partition.
    void NoteMoved(StoragePartitionId from, StoragePartitionId to)
    {
        NoteChanged(from);
        NoteChanged(to);
    }

    // Counts registrations, removals and partition moves, so a reader can tell cheaply
    // whether which identified entities stand where has changed since it last looked.
    [[nodiscard]] std::uint64_t Changes() const { return Changes_; }
    // The count at the last change in `partition`; zero for none. A reader that kept a partition's
    // answer at count N needs a new one only when this exceeds N.
    [[nodiscard]] std::uint64_t ChangedAt(StoragePartitionId partition) const
    {
        return partition.Value < PartitionChanges_.size() ? PartitionChanges_[partition.Value] : 0;
    }

    [[nodiscard]] EntityId TryResolve(PersistentEntityId id) const
    {
        const auto it = Entries_.find(id);
        return it != Entries_.end() ? it->second : EntityId{};
    }

    [[nodiscard]] std::size_t Count() const { return Entries_.size(); }
    [[nodiscard]] std::size_t CollisionCount() const { return Collisions_; }

private:
    void NoteChanged(StoragePartitionId partition)
    {
        ++Changes_;
        if (partition.Value >= PartitionChanges_.size())
            PartitionChanges_.resize(partition.Value + 1u, 0);
        PartitionChanges_[partition.Value] = Changes_;
    }

    std::unordered_map<PersistentEntityId, EntityId> Entries_;
    std::size_t Collisions_ = 0;
    std::uint64_t Changes_ = 0;
    // By partition value, which is bounded by the world's 16-bit partition table.
    std::vector<std::uint64_t> PartitionChanges_;
};
