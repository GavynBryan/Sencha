#pragma once

#include <core/identity/StrongId.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <world/relocation/RelocationTurns.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

class World;

//=============================================================================
// Replication components
//
// What the replication writer reads off an entity: whether it travels at all,
// who it belongs to, and whose input currently reaches it. All plain data, and
// all absent from the overwhelming majority of entities -- a level's worth of
// authored geometry carries none of them, which is what keeps the writer's work
// proportional to what actually moves rather than to what exists.
//=============================================================================

//-----------------------------------------------------------------------------
// NetReplicated
//
// Opts one entity into replication. Deliberately per-entity rather than implied
// by carrying a replicated component: nearly everything in a level has a
// transform, and almost none of it is worth a byte per tick.
//
// The authority marks what it sends. A client's copy carries the mark for as long
// as it has a name on the wire there, so that what both simulate asks alike.
//-----------------------------------------------------------------------------
struct SENCHA_COMPONENT("sencha.net_replicated") NetReplicated
{
};

static_assert(std::is_empty_v<NetReplicated>,
              "NetReplicated is a tag: presence is its whole meaning");

// Whether the authority tells other machines of `entity`, so that one it has not named yet will be. What this turns
// away and has no name already can never be named to them. On a client, whether the authority tells it of `entity`.
[[nodiscard]] bool IsReplicated(const World& world, EntityId entity);
// Nothing in a World that replicates nothing, or for an entity that has ended.
void MarkReplicated(World& world, EntityId entity);
void UnmarkReplicated(World& world, EntityId entity);

//-----------------------------------------------------------------------------
// NetOwner
//
// Which peer's inputs drive this entity, and therefore which peer sees its
// owner-only fields. Absent, or present and invalid, means the authority owns
// it -- an authored door and a server-driven turret both simply have no owner.
//
// Ownership itself travels: a client cannot know which entity is its own until
// the authority says so, and everything owner-only keys off it. So it is in
// the replicated table like any other data.
//-----------------------------------------------------------------------------
// No peer. PeerId mints from one, so zero can never name one, and an entity
// nobody owns and an entity the authority owns are deliberately the same thing.
//
// Write this rather than removing the component. A snapshot carries values, and
// a client reads the owner every tick to decide what it may be shown, so
// "no longer yours" has to be a number rather than an absence.
inline constexpr std::uint32_t kNetAuthorityPeer = 0;

struct SENCHA_COMPONENT("sencha.net_owner")
       SENCHA_SCHEMA("NetOwner")
       SENCHA_REPLICATED
NetOwner
{
    // Deliberately the raw peer number rather than PeerId: components are data,
    // and the wire codec addresses plain scalars. The session converts.
    SENCHA_FIELD("peer")
    std::uint32_t Peer = 0;
};

static_assert(std::is_trivially_copyable_v<NetOwner>,
              "NetOwner must be trivially copyable to live in ECS chunks");

// A peer's commands are carried through the relocations they missed by the turns
// the owned entity keeps (docs/plans/networking.md, section 7.5).
template <>
struct ComponentTraits<NetOwner>
{
    using DerivedComponents = std::tuple<RelocationTurns>;
};

//-----------------------------------------------------------------------------
// NetDrivenBy
//
// Which peer's input currently reaches this entity, and a client's whole answer
// to which of the entities it holds is the one it drives.
//
// Carries the peer rather than the player entity or the input source, because a
// peer number is a name both machines already agree on: an entity handle means
// nothing across the wire, and a source id means something different on each
// machine -- on the authority it names a peer's command buffer, while on that
// peer's own machine the same entity reads the devices on the desk.
//
// Distinct from NetOwner, which says who a thing belongs to. The two agree for a
// player's own pawn and part company the moment somebody drives a vehicle they
// do not own -- which is also what decides that a driver disconnecting does not
// take the vehicle with them.
//
// Replicated because a client cannot tell which of the entities it holds is the
// one its own input reaches until the authority says so.
//-----------------------------------------------------------------------------
struct SENCHA_COMPONENT("sencha.net_driven_by")
       SENCHA_SCHEMA("NetDrivenBy")
       SENCHA_REPLICATED
NetDrivenBy
{
    SENCHA_FIELD("peer")
    std::uint32_t Peer = kNetAuthorityPeer;
};

static_assert(std::is_trivially_copyable_v<NetDrivenBy>,
              "NetDrivenBy must be trivially copyable to live in ECS chunks");

// Read by the authority alone; it does not travel.
inline constexpr std::size_t kNetRelevanceAnchorDepth = 8;

struct SENCHA_COMPONENT("sencha.net_relevance_anchor") NetRelevanceAnchor
{
    EntityId Anchor;
};

static_assert(std::is_trivially_copyable_v<NetRelevanceAnchor>,
              "NetRelevanceAnchor must be trivially copyable to live in ECS chunks");

#if !defined(SENCHA_CODEGEN)
#  include <net/NetReplicationComponents.sencha.h>
#endif
