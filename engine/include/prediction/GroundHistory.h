#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class PhysicsWorld;
class World;

// Where what moves beside a predicted character was on each of its recent ticks, and which of it the character rode
// (docs/gameplay/movement.md, "Moving ground on a predicting client").
class GroundHistory
{
public:
    static constexpr std::size_t kTicks = 64; // as many as the commands kept to replay
    static constexpr float kReach = 3.0f;     // metres: further than a correction puts a character from where it was
    static constexpr std::uint64_t kLongJump = 120; // ticks

    struct Body
    {
        EntityId Entity;
        BodyMotionState Motion;
    };

    struct Tick
    {
        EntityId Character;
        std::uint64_t Number = 0;
        std::uint32_t CharacterSerial = 0; // RelocationSerial
        bool Stood = false;
        EntityId Ridden{}; // what it stood on, if that moves
        std::uint32_t RiddenSerial = 0;
        Vec3d RiddenVelocity = Vec3d::Zero(); // under its feet
        std::vector<Body> Bodies{};
    };

    // After the tick's physics and its characters.
    void Record(const World& world, const PhysicsWorld& physics, EntityId character, std::uint64_t tick);
    // None for one not kept.
    [[nodiscard]] const Tick* Find(EntityId character, std::uint64_t tick) const;

    // From where the authority last had the character standing to where that is on this client's own ground. One in the
    // air keeps it until it lands, as it no longer moves with what it left.
    void KeepLag(const Vec3d& lag, const Tick& stood);
    void ForgetLag() { Lag = {}; }
    // Zero for another character, for one gone through a link since, and once it is older than a long jump.
    [[nodiscard]] Vec3d LagOn(const Tick& tick) const;

private:
    struct KeptLag
    {
        EntityId Character;
        std::uint32_t CharacterSerial = 0;
        std::uint64_t Since = 0;
        Vec3d Offset = Vec3d::Zero();
    };

    std::array<Tick, kTicks> Ticks{};
    KeptLag Lag;
    std::vector<EntityId> Near;
};
