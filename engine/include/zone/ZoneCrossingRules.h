#pragma once

#include <ecs/Query.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

class World;

// Ordered by restriction: where two modules claim one entity, the stricter rule
// holds.
enum class ZoneCrossingRule : std::uint8_t
{
    Unclaimed,
    Crosses,
    // Crosses only with CrossesZones; otherwise put back at the plane.
    HomeBound,
    Never,
};

struct ZoneCrossingRow
{
    ZoneCrossingRule Rule = ZoneCrossingRule::Unclaimed;
    // The shape kept clear of the plane when the entity is put back.
    float CapsuleRadius = 0.0f;
    float CapsuleHalfHeight = 0.0f;

    void Claim(ZoneCrossingRule rule) { Rule = std::max(Rule, rule); }
};

using ZoneCrossingChunk = ChunkView<Read<WorldTransform>>;
// Claims the rows of `chunk` whose components belong to the registering module.
using ZoneCrossingClassifyFn = void (*)(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows);

// A World resource. The module that moves a kind of entity registers whether it
// crosses docks, so the membership step reads no mover's components
// (docs/zone/membership.md, "Who may cross").
class ZoneCrossingRules
{
public:
    // Registering the same function again changes nothing.
    void Register(ZoneCrossingClassifyFn classify);

    // Fills `rows` (one per row of `chunk`) and applies CrossesZones. False when
    // no row is a candidate.
    bool Classify(const World& world, const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows) const;

private:
    std::vector<ZoneCrossingClassifyFn> Classifiers;
};

void InstallZoneCrossingRule(World& world, ZoneCrossingClassifyFn classify);
