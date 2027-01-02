#pragma once

#include <physics/BodyGroup.h>

#include <cstddef>
#include <unordered_map>
#include <vector>

// Which bodies are of one group. Each is in one at most, and is forgotten as it is removed from the world, so none
// named here is gone.
class BodyGroups
{
public:
    // Each body live, and none in a group yet.
    void Add(const BodyGroup& group);
    // Without its leader a group is no more, and each of the others is on its own.
    void Forget(PhysicsBodyId body);

    [[nodiscard]] BodyGroup Of(PhysicsBodyId body) const;
    [[nodiscard]] PhysicsBodyId LeaderOf(PhysicsBodyId body) const;
    [[nodiscard]] bool IsInOne(PhysicsBodyId body) const { return Leaders.contains(body); }

    [[nodiscard]] std::size_t Count() const { return Groups.size(); }
    // In the order of their leaders' ids.
    [[nodiscard]] BodyGroup At(std::size_t index) const;

private:
    struct Held
    {
        PhysicsBodyId Leader;
        std::vector<PhysicsBodyId> Others;
        float Buoyancy;
    };

    [[nodiscard]] std::vector<Held>::const_iterator Find(PhysicsBodyId leader) const;

    std::vector<Held> Groups; // by leader
    std::unordered_map<PhysicsBodyId, PhysicsBodyId> Leaders; // of each body in a group, its leader's own too
};
