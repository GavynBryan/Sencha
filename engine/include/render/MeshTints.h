#pragma once

#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <presentation/EffectTiming.h>
#include <render/MeshTint.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

class FixedSimulationLoop;
class World;

struct MeshTintSpec
{
    EntityId Entity;
    MeshTint Tint;
    EffectEnvelope Envelope;
};

// A World resource, local to this machine and never replicated: the tints meshes
// wear, once or for as long as a holder asks.
class MeshTints
{
public:
    static constexpr std::size_t kMaxFlashes = 256;

    // No sudden rise or fade, and no glow in a flash.
    bool ReducedFlashing = false;

    // Past kMaxFlashes the one that would end soonest gives way.
    void Flash(MeshTintSpec spec, std::uint64_t tick, double tickSeconds);
    // Holding again for the same holder eases from what it shows to the new tint.
    void Hold(MeshTintSpec spec, std::uint64_t tick, double tickSeconds, const LeaseOwner& holder);
    void Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds);
    void Update(const World& world, const PresentationClock& now);

    [[nodiscard]] PackedMeshTint On(EntityId entity) const;
    [[nodiscard]] std::size_t FlashCount() const { return Flashes.size(); }
    [[nodiscard]] std::size_t HeldCount() const { return HeldTints.size(); }

private:
    struct FlashTint
    {
        EntityId Entity;
        EffectTiming Timing;
        MeshTint Tint;
    };

    struct HeldTint
    {
        EntityId Entity;
        // Kept after Timing.Holder is let go, so that taking it again goes on from the fade.
        LeaseOwner Taker;
        EffectTiming Timing{};
        MeshTint From{};
        MeshTint To{};

        [[nodiscard]] MeshTint ShownAt(double elapsed) const;
    };

    void LayOver(EntityId entity, const MeshTint& tint);

    // In the order they were first taken, the later over the earlier; flashes lie over them all.
    std::vector<HeldTint> HeldTints;
    std::vector<FlashTint> Flashes;
    std::unordered_map<EntityId, MeshTint, EntityIdHash> Shown;
};

// Advances the World's tints to this frame's presentation time.
void PresentMeshTints(World& world, const FixedSimulationLoop& clock, double presentationAlpha);
