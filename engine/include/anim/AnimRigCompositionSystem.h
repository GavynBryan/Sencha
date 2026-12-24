#pragma once

#include <anim/AnimRig.h>
#include <anim/AnimRigBinding.h>
#include <anim/AnimRigComposition.h>
#include <ecs/Query.h>

#include <cstdint>
#include <optional>
#include <unordered_set>

class CommandBuffer;
class LoggingProvider;
class StoragePartitionSet;
struct FixedLogicContext;

// What asks for an entity's animation on one machine.
struct AnimRigDemand
{
    bool MachineDraws = false;
    bool PoseDrawn = false;
    bool PoseSimulated = false;
};

// What an entity playing `rig` is composed to (docs/gameplay/animation.md, "Taking part").
[[nodiscard]] AnimRigComposition ComposedFor(const AnimBoundRig& rig, const AnimRigDemand& demand);

// Queues the adds and removes that take `entity` from `from` to `to`.
void ComposeAnimRigParts(EntityId entity, AnimRigParts from, AnimRigParts to, CommandBuffer& commands);

// The one owner of which animation components a rigged entity carries: it composes
// each entity to its rig's parts whenever those change, and takes them back from an
// entity whose rig is gone. Runs before anything reads them.
class AnimRigCompositionSystem
{
public:
    explicit AnimRigCompositionSystem(bool machineDraws, LoggingProvider* logging = nullptr);

    void FixedLogic(FixedLogicContext& ctx);
    // Outside a schedule: the preview and tests.
    void Compose(World& world);

private:
    void ComposeImpl(World& world, const StoragePartitionSet* partitions);

    // Reports a rig's diagnostics once per binding generation: every rigged entity,
    // whatever it carries, is composed here first.
    void Report(const AnimBoundRig& rig);

    bool MachineDraws = true;
    LoggingProvider* Logging = nullptr;
    std::unordered_set<std::uint64_t> Reported;
    const World* LastWorld = nullptr;
    std::optional<Query<Read<AnimRig>, Write<AnimRigComposition>>> Rigged;
    std::optional<Query<Read<AnimRigComposition>, Without<AnimRig>>> Orphans;
};
