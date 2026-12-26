#pragma once

#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <presentation/EffectTiming.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

class World;

// How far something has swept over a mesh, from 0 to 1, and from where: docs/renderer/mesh-sweeps.md.
struct MeshSweep
{
    // In the entity's own space, so that it stays where it struck as the entity moves.
    Vec3d From = Vec3d::Zero();
    float Amount = 0.0f;

    friend bool operator==(const MeshSweep&, const MeshSweep&) = default;
};

// As a draw carries it: From in the world, then Amount. All zero for no sweep.
[[nodiscard]] Vec4 SweepInWorld(const MeshSweep& sweep, const Mat4& worldMatrix);

struct MeshSweepSpec
{
    EntityId Entity;
    MeshSweep Sweep;
    // To Sweep.Amount from what is shown, at one pace. Let go, it is gone at once.
    float Seconds = 0.0f;
};

// A World resource, local to this machine and never replicated.
class MeshSweeps
{
public:
    void Hold(const MeshSweepSpec& spec, std::uint64_t tick, double tickSeconds, const LeaseOwner& holder);
    void Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds);
    void Update(const World& world, const PresentationClock& now);

    // Where several holders sweep one mesh, that of the holder who came last.
    [[nodiscard]] MeshSweep On(EntityId entity) const;
    [[nodiscard]] std::size_t HeldCount() const { return HeldSweeps.size(); }

private:
    struct HeldSweep
    {
        EntityId Entity;
        LeaseOwner LastHolder; // kept once it is let go, for TakeUpHold
        EffectTiming Timing{};
        float FromAmount = 0.0f;
        MeshSweep To{};

        [[nodiscard]] float AmountAt(double elapsed) const;
    };

    // In the order they were first taken.
    std::vector<HeldSweep> HeldSweeps;
    std::unordered_map<EntityId, MeshSweep, EntityIdHash> Shown;
};
