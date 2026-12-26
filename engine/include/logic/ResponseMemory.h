#pragma once

#include <authored/AuthoredOccurrence.h>
#include <authored/SavedOccurrence.h>
#include <core/containers/ListPool.h>
#include <core/handle/Owned.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <logic/EntitySlots.h>
#include <logic/ResponseSet.h>
#include <world/identity/PersistableRef.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

class World;

// An admitted response, with everything it needs captured: a recipient that
// ends before the pass still runs it, and nothing here points into ECS storage.
// One that was answered holds no occurrence.
struct WaitingResponse
{
    EntityId Recipient;
    EntityId Instigator;
    StoragePartitionId Partition;
    // Its zone is unloading: once the recipient is gone with it, so is this.
    bool Unloading = false;
    // It waited for its zone, so the queue's capacity is not asked again.
    bool Woken = false;
    ResponseSetKey Set{};
    VerbSequenceKey Sequence{};
    std::uint64_t KeyHash = 0;
    // It runs in a later one. Before the first for one that was loaded as this process began.
    std::int64_t Tick = 0;
    HeldOccurrence Occurrence;
    // Of the entity it happened at, which may have ended since.
    PersistentEntityId Source;
    HeldList<EntitySlotLists> Slots;
    // The recipient may end first, and its hold on them with it.
    Owned<ResponseSetKey> Assets;
    std::uint8_t Binding = 0;
    bool Once = false;
    ResponseCooldownScope Scope = ResponseCooldownScope::Binding;
    float CooldownSeconds = 0.0f;
};

// One that a save brought back, until its zone next runs.
struct LoadedResponse
{
    EntityId Recipient;
    std::uint64_t KeyHash = 0;
    RecalledOccurrence Recalled;
    // Its place among everything that waited, and how many ticks it had still to wait.
    std::uint64_t Turn = 0;
    std::uint64_t RemainingTicks = 0;
};

struct ResponseCooldown
{
    std::uint64_t KeyHash = 0;
    // Nobody for one that holds everyone back.
    PersistableRef Instigator;
    std::uint64_t Until = 0;
};

// What the World's responses remember beyond their component: what waits to run, and what
// cools. ResponsesSystem's, and here so that a save can hold it and put it back.
// docs/gameplay/responses.md, "What persists".
struct ResponseMemory
{
    // The events of what was loaded. First, since everything below may hold some.
    AuthoredOccurrencePool Recalled;
    // In the order they run.
    std::vector<WaitingResponse> Waiting;
    // Those whose zone runs no logic now. They are not counted against the queue's capacity.
    std::vector<WaitingResponse> Asleep;
    std::vector<LoadedResponse> Loaded;
    std::unordered_map<EntityId, std::vector<ResponseCooldown>, EntityIdHash> Cooling;
    // The entities whose Responses::Remembers is set.
    std::vector<EntityId> Remembering;
    // The last one that ran.
    std::int64_t Tick = -1;

    [[nodiscard]] bool IsCooling(EntityId recipient, std::uint64_t keyHash, const PersistableRef& instigator,
                                 std::uint64_t tick) const;
    void Cool(EntityId recipient, const ResponseCooldown& cooldown);
    // What it holds for `entity`, or for everyone.
    void Forget(EntityId entity);
    void Clear();
};

// The World's, created on first use.
[[nodiscard]] ResponseMemory& ResponseMemoryOf(World& world);

// What is remembered for one binding of an entity, as its saved form has it: the lists are empty when there is none.
struct SavedResponseMemory
{
    JsonValue::Array Cooling;
    JsonValue::Array Waiting;
};

[[nodiscard]] SavedResponseMemory SaveResponseMemory(const World& world, EntityId entity, std::uint64_t keyHash);
struct LoadedResponseMemory
{
    // Whether there is any that still means something, and whether there was any that did not read.
    bool Any = false;
    bool Broken = false;
};
LoadedResponseMemory LoadResponseMemory(World& world, EntityId entity, std::uint64_t keyHash, const SavedResponseMemory& saved);
