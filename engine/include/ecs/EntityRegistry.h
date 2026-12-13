#pragma once

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

struct EntityLocation
{
    uint32_t           ArchetypeId = UINT32_MAX;
    uint32_t           ChunkIndex  = UINT32_MAX;
    uint32_t           RowIndex    = UINT32_MAX;
    StoragePartitionId Partition   = StoragePartitionId::Default();

    bool IsValid() const { return ArchetypeId != UINT32_MAX; }
};

struct EntityRecord
{
    uint32_t       Generation = 0;
    EntityLocation Location;
    bool           Alive = false;
};

class EntityRegistry
{
public:
    EntityId Create()
    {
        if (!FreeList.empty())
        {
            const EntityIndex idx = FreeList.back();
            FreeList.pop_back();
            Records[idx].Alive = true;
            return EntityId{ idx, Records[idx].Generation };
        }

        const EntityIndex idx = static_cast<EntityIndex>(Records.size());
        Records.push_back(EntityRecord{ 1, EntityLocation{}, true });
        return EntityId{ idx, 1 };
    }

    void Destroy(EntityId entity)
    {
        assert(IsAlive(entity));
        EntityRecord& rec = Records[entity.Index];
        rec.Alive    = false;
        ++rec.Generation;
        if (rec.Generation == 0)
            rec.Generation = 1;
        rec.Location = EntityLocation{};
        FreeList.push_back(entity.Index);
    }

    bool IsAlive(EntityId entity) const
    {
        if (entity.Index >= Records.size()) return false;
        const EntityRecord& rec = Records[entity.Index];
        return rec.Alive && rec.Generation == entity.Generation;
    }

    EntityLocation GetLocation(EntityId entity) const
    {
        assert(IsAlive(entity));
        return Records[entity.Index].Location;
    }

    void SetLocation(EntityId entity, EntityLocation loc)
    {
        assert(entity.Index < Records.size());
        Records[entity.Index].Location = loc;
    }

    void SetLocationByIndex(EntityIndex idx, EntityLocation loc)
    {
        assert(idx < Records.size());
        Records[idx].Location = loc;
    }

    EntityLocation GetLocationByIndex(EntityIndex idx) const
    {
        assert(idx < Records.size());
        return Records[idx].Location;
    }

    uint32_t GenerationForIndex(EntityIndex idx) const
    {
        assert(idx < Records.size());
        return Records[idx].Generation;
    }

    size_t Count() const
    {
        assert(Records.size() >= FreeList.size());
        return Records.size() - FreeList.size();
    }

    std::vector<EntityId> GetAliveEntities() const
    {
        std::vector<EntityId> result;
        result.reserve(Count());
        for (EntityIndex index = 0; index < Records.size(); ++index)
        {
            const EntityRecord& record = Records[index];
            if (record.Alive)
                result.push_back(EntityId{ index, record.Generation });
        }
        return result;
    }

private:
    std::vector<EntityRecord> Records;
    std::vector<EntityIndex>  FreeList;
};
