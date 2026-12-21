#pragma once

#include <ecs/EntityId.h>
#include <zone/CrossingRefusal.h>

#include <array>
#include <cstddef>
#include <cstdint>

class BodiesAtApertures;
class World;
struct LocalCollisionKey;

struct BodyCrossingStats
{
    std::uint64_t Crossed = 0;
    // Crossings whose rest of the step reached a second aperture; one hop a tick.
    std::uint64_t StoppedAtSecondAperture = 0;
    // Bodies held in front of a plane, by what kept them there.
    std::array<std::uint64_t, static_cast<std::size_t>(CrossingRefusal::Count)> Held{};
};

// Whether the aperture refuses the body on every machine alike, or refuses anyone who sits on it now: the answer
// BodiesAtApertures::SetClosedTo takes.
[[nodiscard]] bool ApertureClosedToBody(const World& world, EntityId body, LocalCollisionKey aperture);

// Carries each dynamic body whose centre of mass the last step took through an aperture out of the
// link's other end, or holds it in front where the link does not take it. After the step, outside
// any query (docs/zone/links.md, "Bodies").
void CrossSweptBodies(World& world, BodiesAtApertures& bodies, BodyCrossingStats& stats);

// Tells the world's CrossingPoints the centre of mass of each body the last step swept near an aperture.
void PublishCrossingPoints(World& world, const BodiesAtApertures& bodies);
