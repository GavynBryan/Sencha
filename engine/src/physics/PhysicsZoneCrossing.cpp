#include <physics/PhysicsRegistration.h>

#include <zone/ZoneCrossingRules.h>

#include <algorithm>

namespace
{
    void ClassifyBodies(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows)
    {
        const auto bodies = chunk.TryRead<RigidBody>();
        for (std::size_t row = 0; row < bodies.size(); ++row)
            rows[row].Claim(bodies[row].Motion == BodyMotion::Dynamic ? ZoneCrossingRule::Crosses
                                                                      : ZoneCrossingRule::Never);
        const auto capsules = chunk.TryRead<CharacterController>();
        for (std::size_t row = 0; row < capsules.size(); ++row)
        {
            rows[row].CapsuleRadius = capsules[row].Radius;
            rows[row].CapsuleHalfHeight = std::max(0.0f, capsules[row].Height * 0.5f - capsules[row].Radius);
        }
    }
}

void InstallPhysicsZoneCrossing(World& world)
{
    InstallZoneCrossingRule(world, &ClassifyBodies);
}
