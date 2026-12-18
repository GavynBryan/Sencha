#pragma once

#include <ecs/EntityId.h>
#include <physics/PhysicsConstraintTypes.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

class PhysicsWorld;
class World;

// What the bindings that make a backend constraint of a component share. Each keeps one record per
// entity, sorted by it.

// Keeps a record for every entity of `present`, which it sorts, and for no other.
template <typename Record, typename Release>
void KeepRecordsOf(std::vector<EntityId>& present, std::vector<Record>& records, Release release)
{
    std::ranges::sort(present);
    std::erase_if(records, [&](Record& record) {
        if (std::ranges::binary_search(present, record.Entity))
            return false;
        release(record);
        return true;
    });
    const std::size_t known = records.size();
    std::vector<Record> arrived;
    for (const EntityId entity : present)
        if (!std::ranges::binary_search(records, entity, {}, &Record::Entity))
            arrived.push_back(Record{ .Entity = entity });
    records.insert(records.end(), arrived.begin(), arrived.end());
    std::ranges::inplace_merge(records, records.begin() + static_cast<std::ptrdiff_t>(known), {}, &Record::Entity);
}

// The number of records when there is none of `entity`.
template <typename Record>
[[nodiscard]] std::size_t IndexOfRecord(const std::vector<Record>& records, EntityId entity)
{
    const auto at = std::ranges::lower_bound(records, entity, {}, &Record::Entity);
    return at != records.end() && at->Entity == entity ? static_cast<std::size_t>(at - records.begin())
                                                       : records.size();
}

struct EntityConstraint
{
    EntityId Entity;
    PhysicsConstraintId Constraint;
};

// Solves constraints by where their entities are saved, not by when each was last made.
void OrderBySaveIdentity(const World& world, PhysicsWorld& simulation, std::span<const EntityConstraint> constraints);

template <typename Record>
void OrderRecordsBySaveIdentity(const World& world, PhysicsWorld& simulation, const std::vector<Record>& records)
{
    std::vector<EntityConstraint> made;
    made.reserve(records.size());
    for (const Record& record : records)
        made.push_back({ record.Entity, record.Constraint });
    OrderBySaveIdentity(world, simulation, made);
}

// What a log calls an entity: its persistent id where it has one.
[[nodiscard]] std::string NameForLog(const World& world, EntityId entity);
