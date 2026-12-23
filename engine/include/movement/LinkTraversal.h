#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>
#include <zone/WorldPartitionIds.h>

#include <cstdint>
#include <optional>

class CharacterMoverPool;
class World;
struct LocalCollisionKey;
struct ResolvedLinkEnd;

// Character traversal through world links: docs/zone/links.md, "Character traversal".

// The static geometry at one aperture of a link: its local collision set, the
// level's where the movers have no sets, and none while its sets are not built.
[[nodiscard]] std::optional<StaticCollisionSource> StaticCollisionAt(const CharacterMoverPool* movers, LinkId link,
                                                                     DockSide side);

// Whether the aperture refuses the character on every machine alike, so its floor stays
// closed: the answer CharacterMoverPool::SetApertureClosedTo takes.
[[nodiscard]] bool ApertureClosedTo(const World& world, EntityId character, LocalCollisionKey aperture);

// The part of a tick between two sweeps, so a commit's tick fraction is where in
// the whole tick it happened.
struct SweepSpan
{
    float Begin = 0.0f;
    float End = 1.0f;
};

// Judges one sweep of a character's capsule centre against the resolved links: senses what it
// shows, decides (DecideLinkCrossing), then applies the decision and records what happened.
// `wishDir` is the wish the sweep was made under, as it points in the world (IntentInWorld).
// Owner thread, outside any query: a commit relocates and may move partitions.
void AdvanceLinkCrossing(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& from,
                         const Vec3d& to, SweepSpan span = {}, const Vec3d& wishDir = Vec3d::Zero());

enum class LinkWay : std::uint8_t
{
    In,
    // Back the way it came while what carries it is still partway through, which a one-way link lets it.
    Back,
};

// Takes a character that something else moves, such as its seat, through the link by the same admission, zone,
// aim and events. Whatever moves it has its place: no room is asked for and it is owed no rise. False, with
// nothing changed, when the link does not take it.
bool CarryCharacterThroughLink(World& world, EntityId character, const ResolvedLinkEnd& entered, LinkWay way,
                               float tickFraction);
