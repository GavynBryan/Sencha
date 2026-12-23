#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class World;

// Who turns an entity's gravity, as SetGravityFrame is told.
struct GravityFrameCause
{
    // What did it, such as the verb's name.
    std::string_view What;
    // The entity behind it, such as a link. Invalid when there is none.
    EntityId Source{};
    std::uint64_t Tick = 0;
};

struct GravityFrameChange
{
    EntityId Entity;
    std::string What;
    EntityId Source{};
    std::uint64_t Tick = 0;
    Vec3d UpBefore = Vec3d::Up();
};

// The last change of each living entity ever turned, by entity. A World resource for looking at what happened:
// this machine's own, never saved, sent or read by the simulation.
struct GravityFrameChanges
{
    std::vector<GravityFrameChange> ByEntity;
};

void RecordGravityFrameChange(World& world, EntityId entity, const GravityFrameCause& cause, const Vec3d& upBefore);

// Null for one nothing has turned on this machine. Good until the next change.
[[nodiscard]] const GravityFrameChange* LastGravityFrameChange(const World& world, EntityId entity);
