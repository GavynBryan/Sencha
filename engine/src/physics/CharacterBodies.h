#pragma once

// Internal Jolt-side header: the characters of a world by the body each carries, which is how another character meets
// one (docs/physics/rigid-bodies.md, "Characters and characters").

#include <Jolt/Jolt.h>

#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

#include <cstdint>
#include <unordered_map>

namespace JPH
{
class CharacterVirtual;
}

class CharacterBodies
{
public:
    void Add(PhysicsBodyId body, const JPH::CharacterVirtual& character);
    void Forget(PhysicsBodyId body) { Characters.erase(body); }
    [[nodiscard]] std::size_t Count() const { return Characters.size(); }

    void BeginStep() { ++StepCount; }
    // At `velocity`, in the world's time.
    void NoteMove(PhysicsBodyId body, const Vec3d& velocity);
    void SetAside(PhysicsBodyId body, bool aside);

    // Whether `mover` goes through `other`, which has stood aside or stands on it.
    [[nodiscard]] bool GoesThrough(PhysicsBodyId mover, PhysicsBodyId other) const;
    // Whether `ground` is under the feet of `character` and no steeper than it can stand on. What the backend says the
    // character stands on is no answer while it moves, as that is forgotten on the way.
    [[nodiscard]] bool HasUnderFeet(const JPH::CharacterVirtual& character, PhysicsBodyId ground) const;
    // Zero for one that has not moved lately.
    [[nodiscard]] Vec3d VelocityOf(PhysicsBodyId body) const;

private:
    struct Entry
    {
        const JPH::CharacterVirtual* Character = nullptr;
        Vec3d Velocity = Vec3d::Zero();
        std::uint64_t MovedAt = 0; // in steps
        bool Aside = false;
    };

    [[nodiscard]] const Entry* Find(PhysicsBodyId body) const;
    // In this step or the last: one whose turn is yet to come in this step last moved in that one.
    [[nodiscard]] bool HasMovedLately(const Entry& entry) const { return entry.MovedAt + 1 >= StepCount; }

    std::unordered_map<PhysicsBodyId, Entry> Characters;
    std::uint64_t StepCount = 0;
};
