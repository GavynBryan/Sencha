# Entity zone membership

Which zone a live entity belongs to, how it changes, and who may change it.
The approved design is `docs/plans/zone-membership-execution.md`; this page
describes what is built.

## Membership is the storage partition

A live entity belongs to the zone whose storage partition holds it.
`RuntimeWorld::ZoneOf` answers the question; no component stores a zone. The
persistent partition belongs to no zone.

## The transfer

`RuntimeWorld::MoveEntitiesToZones(span<const ZoneTransfer>, span<ZoneTransferOutcome>)`
is the one way a live entity changes zone or storage partition. An invalid
destination names the persistent partition. `MoveEntityToZone` is its
one-entry form, and `MoveEntityToPersistent` the same with the persistent
partition. It runs on the owner thread, outside any query.

- Each entry is refused with a reason (`ZoneTransferOutcome`): a dead entity
  (`Gone`), a child (`Parented`, a child's zone is its parent's), a held record
  (`Held`, its zone is its holder's), or a destination zone that is not
  resident. The persistent partition refuses the first three the same way.
- Each accepted root moves with `World::MoveEntityToPartition`, keeping its
  generational id and signature; then `DispatchPartitionMoves` runs once.
- What moves with a root is exactly what the registered `PartitionFollowers`
  move:
  - held records (`world/held/HeldRecords.cpp`);
  - `Parent` descendants (`world/transform/TransformHierarchy.cpp`). The
    follower builds one child map from a single `Parent` scan per dispatch
    round that has moves (`RootAndDescendants`). An attachment carries
    `Parent` naming what it is mounted on (`attach/Attachment.cpp`), so this
    follower carries attachments too; `InstallAttachments` installs it.
- Scene-instance groups are not followers: an unparented member moves on its
  own.
- An authored held record that follows its holder into another partition first
  leaves its authored identity (`LeaveAuthoredSelf`, group and identity), with
  everything it holds. The origin then records the authored id destroyed and
  never remakes it. So an authored held record is always in its authoring
  zone's partition.

Invariant, checked by tests: a child is in its parent's partition.

## The membership step

`ZoneTraversalTable` (a World resource, `zone/ZoneMembership.h`) is the step
that changes membership as entities move through docks.

When it runs:
- in `FramePhase::Simulate`, once per fixed tick, after `RunPostFixed` and
  before the tick's pose is captured;
- only while a world manifest is loaded, and only on the authority; clients
  never sweep. On a tick it does not run, `ZoneTraversalTable::Idle` forgets
  that tick's seeds and placements and every previous entry, so a scene level
  launching projectiles holds nothing for a step that never reads it;
- on the serial path, in (archetype, chunk, row) order.

Candidates are roots (no `Parent`, no `Held`) with a `WorldTransform`, in the
frame's Physics and Logic zone partitions; the persistent partition is never
swept. A chunk with none of the components below is skipped whole, so a static
population costs a chunk visit and no plane tests.

The table holds one entry per candidate, `{entity, position, suppressed dock}`,
sorted by entity and rebuilt every tick with retained capacity. For each
candidate:
- it looks up the previous entry (or a seed);
- if the position changed, it runs `AdvanceZoneTraversal` from the previous
  position to the current one, against the docks of the entity's own zone;
- it writes the new entry.

An entity with no previous entry and no seed is entered where it stands and
crosses nothing that tick (`ZoneMembershipCounts::Unseeded` counts these). A
creator that knows where an entity started seeds it with `SeedZoneTraversal`;
a projectile's launch seeds its origin, which counts only where a game's rule
lets projectiles cross. Entities that stop being candidates
drop out on the rebuild.

Physics-only partitions get their `WorldTransform` at the head of the next
physics step, so they are swept one tick late. This is deterministic.

## Who may cross

`AdmitCrossing` (`zone/CrossingAdmission.h`) is the one answer to whether an
entity may cross an edge into another zone's space and where it is stored
after, for a dock end and a link end alike. The membership step asks it at
every dock a sweep would cross (`DockCrossingOptions::Admit`); link traversal
and projectiles ask it at every link end (`docs/zone/links.md`, "Who may
cross"). `CrossingEnd` is what it reads of the end: the side entered, the
edge's `Directions`, whether it is upright (a dock always is), and the zone
past it with its partition and this frame's participation. A dock's end reads
the zone's live residency from the `RuntimeWorld` the step owns; a link's, the
partitions and participation `ResolvedLinks` refreshed at the head of the frame,
which also rebuilds whenever a zone's residency changes or an aperture dies, and
residency changes only before it.

What it reads of the entity is its crossing row (`ZoneCrossingRow`), from the
crossing rules in `ZoneRules` ("Rules other modules give", below), then
`CrossesZones`:

| Root | Row |
|---|---|
| Dynamic `RigidBody` | crosses |
| Character (`CharacterMovement`) with `CrossesZones` | crosses; carries its logic |
| Character without `CrossesZones` | home-bound; carries its logic |
| Navigating agent (`NavAgent`) | as its other rows say; upright |
| Anything else with `CrossesZones` | crosses |
| A projectile, a kinematic or static `RigidBody`, anything else | stays stored where it is |

It refuses, in this order (`CrossingRefusal`):

1. `DestinationNotResident`: the zone past the end is not resident.
2. `NotUpright`: an upright row at an edge that turns more than world up.
3. `Direction`: the edge does not carry travellers in from this side
   (`LetsTravellerIn`, `zone/WorldPartitionManifest.h`, the one predicate for
   docks, links, demand, routes and validation).
4. `BoundToZone`: a home-bound row that would leave the zone storing it.
5. `DestinationNoPhysics`: the zone past the end is not in Physics.
6. `DestinationNoLogic`: a row that carries its logic would move into a zone
   not in Logic. A client does not judge this, for where the authority runs a
   zone's logic is not its own participation's to say.
7. `TransferRefused`: it would move, but `MoveEntitiesToZones` would refuse it
   (`ZoneTransferRefusal`: a child or a held record).

An entity "leaves its zone" when it is stored in a zone partition and the
zone past the end is another; the persistent partition leaves nothing, so a
persistent pawn crosses wherever an edge takes it, and a crossing that ends in
the zone storing the entity is never refused for its row. An admitted crossing
by a row that crosses and leaves its zone names that zone as its transfer;
anything else stays stored where it is, a projectile included, so its logic
runs in the zone that launched it. The admission only names the transfer; the
system that owns the `RuntimeWorld` makes it in the tick that crossed: the
membership step from `DockTraversalResult::Transfer` (the last dock the sweep
crossed), and `LinkTraversalSystem` from `LinkCrossings::Transfers`
(`docs/zone/links.md`, "Commit"). Because refusal 7 and a resident exit are
decided first, no crossing relocates or sweeps on and then fails to move. A
client names no transfer: it mirrors the zone the authority stores the entity in.

Each event vocabulary keeps its own name for a refusal: a dock reports
`Direction` as `BlockedWrongWay`, `DestinationNotResident` and
`DestinationNoPhysics` as `BlockedDestinationNotReady`, and any other as
`Refused` with `DockTraversalResult::Refusal`; a link records the
`CrossingRefusal` itself.

### Rules other modules give

`ZoneRules` (`zone/ZoneRules.h`, a World resource) is the one table of answers
the zone layer asks of the modules that move and sense entities: crossing
claims, and for hunts the traits, the quarry, the hand-off on arrival and the
landing (`docs/zone/hunting.md`).
Each kind is a `ZoneRuleTable` of plain functions. A crossing rule reads a
`ZoneCrossingChunk`, a run of rows of one chunk: the whole chunk for the
membership sweep, one row for a single entity's admission
(`ClassifyZoneCrossing`), which allocates nothing. A rule is registered as the
game's (the default) or the engine's, and a table asks every game rule before
any engine rule, each owner's in registration order, so a game replaces an
engine default by registering its own, before or after the engine does. The
crossing rules all claim; every other table takes the first answer that has a
value, so a rule with nothing to say leaves the answer to the next one.

The engine's defaults live in `zone_rules/` (`RegisterEngineZoneRules`), the one
place that knows both the zone layer and physics, movement, projectiles,
navigation and perception, as `participant_spawn/` is for bodies. `Engine::Run`
registers them; a host or test building its own World and running the
membership step, hunts, link traversal or projectiles registers them itself; a
crossing admitted with none installed asserts, as every row would otherwise
read as unclaimed. `scripts/check_engine_layering.sh`
(rule I) keeps mover and sensor headers out of `zone/`, keeps `zone/` out of
physics, movement and perception except for the few headers link traversal
(`movement/LinkTraversal`, `movement/components/LinkCrossing`) and linked
physics queries read, which it lists by file, and keeps `zone_rules/` out of
every module it composes.

`CrossesZones` (`zone/CrossesZones.h`, `sencha.crosses_zones`) is an authored,
zero-size tag. Nothing else in an entity's state says whether a character may
leave its zone, through a dock or a link, and that is a per-entity design choice. A `ZoneHunt`
(`docs/zone/hunting.md`) implies it; `MayCrossZones` answers for both. It also decides whether
a navigation agent is routed through docks (`docs/navigation/runtime.md`,
"Through docks"); an agent without it is told `DestinationInOtherZone`.

## Outcomes

- **Crossed and allowed:** the transfer the last dock crossed named, if any, is
  queued; none when the sweep ends where the entity is stored. Transfers apply
  after the loop in one `MoveEntitiesToZones`.
- **Refused:** membership is unchanged and the entity is placed at the
  crossing's `SafeSourcePosition`, clear of the plane by its capsule
  (`CharacterController` radius, and half-height on a sloped plane). If it had
  already crossed an earlier dock that tick, it is transferred to the zone it
  reached (the transfer that last admitted dock named). A destination that gains Physics (or Logic) lets the next push
  through. No lease is taken.
- **More docks than the cap** (`kMaxDockCrossingsPerSweep = 4` per entity per
  tick): the entity stays in the last zone it reached. `CapReached` is
  counted, and one warning is logged at each end of an overload period.

Gates block physically and never change membership: a gate's body holds an
entity short of the plane, and a body through the plane is in the next zone,
gate or not.

A focus is a streaming question, not an entity's: it asks no admission, passes
the closed side of a one-way dock unrefused, and is held only by a
destination that is not resident (`RequireResidentDestination`).

## The kernel

`AdvanceZoneTraversal(ZoneId current, ZoneTraversalState&, index, position, options)`
(`zone/DockCrossing.h`) is the bounded-plane test both the focus and the
membership step use (`docs/plans/world-partition/11-zone-runtime-model.md`
§5). The zone is the caller's: a focus records it, and an entity's partition
is it.

The kernel continues through further docks after a crossing, from the
crossing point, up to `options.MaxCrossings`, and stops at the first refusal,
so a home-bound character's refusal is placed against the first plane it met.
`DockTraversalResult::PlaneTests` counts the endpoints it examined.

## Placement

`PlaceEntity(World&, EntityId root, Vec3d)` (`world/relocation/Relocation.h`)
puts a root somewhere without crossing what lies between. It is the relocation
operation's sibling without a mapping (`docs/gameplay/relocation.md`,
"Placement").
- It moves the root and its descendants by one offset and snaps their
  presentation history.
- It runs the relocation `Mirrors` rules. Physics registers the body teleport
  and the mover position there (`InstallPhysicsBackendRelocation`), so the next
  physics step cannot restore the old position.
- It reseeds the membership step (`ReseedZoneTraversal`), so the next sweep
  starts where the entity was put: a placement is never swept as motion, and
  it never changes membership. A caller that puts an entity into another
  zone's space moves it there with `MoveEntitiesToZones` as well, as a hunt
  does.
- It re-resolves the focus that follows the entity, if one does
  (`ZonePlacement::RelocateFocusFollowing`, installed by `LoadedLevel` from
  `FocusSourceFollowing`, `app/SessionParticipantProjection.h`).

`RelocateFocus` resolves by bounds and keeps the current zone while its bounds
still hold the position. Relocating a focus to where its sweep already stands
changes nothing, so a placement that confirms a held-back crossing keeps the
wait for the zone it is entering.

Contract: a game that teleports by writing transforms directly bypasses this
and keeps a stale focus. Discontinuous moves go through `PlaceEntity`.

The fps template's threshold clamp for its pawn is a `PlaceEntity` call.

## Spawns

A projectile gets its partition at spawn from the shared spawn rule
(`ZonePartitionOf`, `zone/ZonePlacement.h`): the spawner's zone partition, else
the zone of the focus that follows it, else the zone whose bounds hold the
point. It stays stored there, through docks and links ("Who may cross"), and
where a link leaves it standing in another zone is recorded ("Standing in
another zone").

## Standing in another zone

Storage is not always where an entity stands. A crossing that keeps an entity
stored where it was (a projectile, or anything else whose crossing row names no
transfer) leaves it in one zone's partition while it stands in another zone's
space. A view draws by partition, so without a record the zone it stands in
would never draw it, and a view of the zone storing it would draw it at a
position that belongs to the other zone. `DisplacedEntities`
(`zone/DisplacedEntities.h`, a World resource made the first time something is
displaced) is that record: one entry per member of the group, `{entity, root,
partition storing it, zone it stands in, that zone's partition}`.

- **Who writes it.** `RelocateThroughLink` (`zone/CrossingAdmission.h`, beside
  the admission whose answer it records) is how a link crossing relocates: it
  calls `RelocateEntity` and, when that succeeds, `RecordStandingZone` with the
  relocated group (`RelocationResult::Group`), the end entered and the
  admission. `ProjectileSystem::CrossLink` and link traversal's commit both go
  through it, so a crossing site cannot relocate without recording. A crossing
  whose exit is in another zone and that names no transfer records the exit
  zone; one into the zone storing it, one that names a transfer, and one from
  the persistent partition forget the root. A further crossing replaces the
  zone. A shot that starts past an opening its instigator is not through is stored in the zone it
  starts in. Where that zone runs no logic it is stored with its instigator, and its launch
  records the zone. So for links the zone stood in is exact: it is the exit zone of the last
  link crossed or started past.
- **Who reads it.** `CollectDisplacedInto(world, partitions, out)` fills a
  `DisplacedInView` for the view's partitions: `Standing`, the entities stored in
  a partition outside the set that stand in one of it, and the strays, the
  entities stored in the set that stand outside it. Mesh, skinned mesh, light and
  shadow-caster extraction call it for every view, main and linked, and so does the
  straddling pre-pass for the partitions it walks, to find the roots standing there. They draw
  `Standing` beside the chunk walk, and the chunk walk skips the strays
  (`DisplacedInView::ForEachRowDrawn`), so a view draws exactly what stands in
  its zones (`docs/renderer/linked-views.md`, "Extracting a view"). A view
  holding both partitions has neither: the chunk walk draws it once.
- **Lifetime.** An entry whose entity is dead or stored elsewhere than when it
  was recorded is never returned. `Prune` runs at the end of
  `RuntimeWorld::FinalizeResidencyProcessing`, so every residency path (the
  frame's `ZoneResidency` phase and a level unload alike) drops those and every
  entry whose zone no longer owns the partition it was recorded with, in the
  same call that releases the partition. A zone unloading takes what stands in it
  out, a partition a later zone reuses inherits nothing, and no reader depends on
  frame ordering. The storing zone unloading destroys the entity. Ids are
  generational, so a reused slot never matches. The resource holds no handles; it
  goes with the World.
- **Limit.** `kMaxDisplacedEntities` (256) group members at once, each member of
  a group counting once; it is not a count of projectiles. A group is recorded
  whole or not at all; a full table first drops what has died. A refused group
  is drawn only by views of the zone storing it, as before this record existed.
  Refusals are counted (`DisplacedEntities::Refused`) and logged once when a run
  of frames with refusals starts and once when it ends
  (`DisplacedEntities::ReportRefusals`, once a frame). A view's collection is
  linear in the entries, at most 256 checks per extractor per view; with no
  entries it is one resource lookup and the chunk walks test no row.

Only link crossings and such a launch write it. Not recorded, and drawn only where stored:

- an entity that stays stored through a **dock** (a projectile, a kinematic or
  static body): the membership step does not sweep rows that never cross, so
  nothing knows which zone it stands in (`docs/deferred.md`, "Displacement
  through docks and at spawn");
- a projectile or spawn made in its **spawner's zone** while the spawner stands
  elsewhere (`ZonePartitionOf` prefers the spawner's zone), unless it is a shot
  that starts past an opening its spawner is not through, which its launch
  records; and a kept projectile reloaded from a save, which comes back without
  its entry (same entry);
- a **client's mirror** of a displaced projectile, whether a crossing or its launch
  displaced it: only the authority flies it, and the record is not replicated (`docs/deferred.md`, "Displaced entities on a
  client"). A client that crosses an entity itself, such as a predicted
  character, records on its own World, since its admission names no transfer.
  That entry ends by the rules above (a later crossing, the entity dying or
  stored elsewhere, its zone going); nothing reconciles it with the authority's
  state (same entry);
- an entity a **placement** puts into another zone's space without the transfer
  the contract asks for, or one authored outside its zone's bounds.

## Saves

A zone's record says what its import must do differently from its cooked
scene (`ZoneStateStore`, `docs/gameplay/saves.md`, "What moved"). For an
authored entity that changes zone:
- the zone that authored it (its origin) keeps a `moved` pointer naming the
  zone that holds it, which means "do not make it";
- the holder writes it in its `gained` list as a `moved` member: its origin,
  its parent's persistent id, its place (its `LocalTransform`, in its parent's
  frame) and its record, which means "make it".

A partition follower installed by `RuntimeWorld` (`RecordZoneTransfers`) sees
every move between two zone partitions and tells the store
(`ZoneStateStore::RecordTransfer`), on the authority, for an identified
authored entity that is not a held record. A child moved by the `Parent`
follower is recorded like its root. A move back into the origin, while the
origin's residency made the entity, erases the pointer and the origin keeps the
entity as a change again. The persistent partition is the world scene's scope
(`RuntimeWorld::PersistentStateScope`), so an authored entity an attachment
carries into it is held by the world scene like any member: its origin points
at `kWorldSceneZone`, the world scene's capture writes it
(`ZoneStateStore::MovedMembersOf`, which `LoadedLevel` adds to what the world
scene imported), and a restore's world-scene import makes it there. A world
with no world scene has no such scope, and such a move records nothing.

At a capture:
- the origin records it destroyed only while no pointer names a holder;
- a member alive in the holder is written; one gone while the pointer names
  the holder was destroyed there, and its origin records it destroyed;
- at the holder's detach, a member not written (`at_detach`, or a game that
  keeps no level state) is forgotten: the pointer goes and the origin makes the
  entity afresh at its next import.

At an import the origin skips a pointed entity, and the holder makes its member
only while the origin's pointer names it and no live entity has its id; then it
wires each member's parent by id, before the zone's held records are made. So
an authored id is at most one of a live entity or a member of the absent zone
its pointer names.

In a game that keeps no level state a pointer holds for the session and is not
saved, since no member is written: a restore makes the entity at home.

An import cancelled before it is published (`RuntimeWorld::CancelZoneImport`)
leaves nothing of its residency in the store: `ZoneStateStore::AbandonResidency`
forgets the authored set and the members it made, as a detach would, with no
capture, so a later capture of the zone cannot read the lost entities as
destroyed.

A hunter moves these records while their zones are away: its member goes from
holder to holder and its origin's pointer follows (`docs/zone/hunting.md`). A
hunter at home in its origin is held by it as its own member first, so its
pointer names its own zone. So is an authored entity brought home to a
residency that did not make it (the origin came back while it was away),
since that residency has no content baseline to diff it against. Either is
written whole only until the origin's next import, which makes it from
content, lays its record over it and drops the pointer and the member, so it
is an authored change again and its later captures are patches.

## Gone or only away

A reference to an entity that is not in the world means one of two things, and
content must be able to tell them apart: the entity ended (it was destroyed), or
it left with its zone and comes back with it. `FindEntity`
(`world/identity/PersistableRef.h`) answers which, for an id or a reference:
none, here, away or ended.

`PersistentEntityIndex` keeps the ended identities. An identified entity that is
destroyed has ended, unless a `PersistentEntityIndex::Leaving` scope is open:
the zone detach, a cancelled or failed import, the world scene's unload and the
parking of held records each open one. An id registered again is no longer
ended.

A level change (`LevelChange::RestateEnded`) forgets the ended ids content
authored and reads the next level's from its records
(`ZoneStateStore::RecordedDestroyedIn`), so a restored level knows what ended in
zones it has not loaded. Ids minted while playing stay ended through travel and
are forgotten by a new game or a restore.

At least the 32,768 most recently ended ids are kept and at most twice that.
Past it the longest ended are forgotten, are counted
(`PersistentEntityIndex::EndedForgotten`), and read as away.

An entity that ended in a zone whose state is forgotten at detach stays ended
until the zone's next import makes it again.

## Client sync

A client never sweeps. It mirrors which zone the authority holds each entity
in, and its imports follow the authority's account of each zone (net protocol
14). A link crossing it predicts relocates the entity and leaves its storage
to the authority's record.

- **Where an entity is.** The change store stamps an entity's
  `ZoneChangedAt` when its zone changes, and on its first pass when a peer
  would not place it there unaided: an entity spawned at run time into a zone,
  or an authored one another zone authored (`ZoneStateStore::MovedMemberOf`).
  A record names the zone while the peer's floor is below that stamp: one bit,
  then the zone as a variable width, zero for the persistent partition. The
  client makes a spawn in that zone's partition and moves a bound entity there
  with `MoveEntitiesToZones`, so what follows it goes too and a child is moved
  by its parent. An entity whose zone is not resident on the client (a stale
  snapshot applied after the zone left) is deferred: the snapshot goes
  unacknowledged and the authority describes it again. The client logs once
  when snapshots start and stop naming zones it lacks.
- **The account.** The authority grants a zone only once the zone is resident
  there, and the grant carries `AccountZone`: the zone's authored ids absent on
  the authority (authored minus live in its partition, so destroyed, moved
  away, or held elsewhere), ascending, and each member another zone authored
  that it holds, as its `moved` gained payload, written as a capture writes it.
  The client keeps the account in its `ZoneStateStore` (`RecordAccount`; a
  revoke forgets it). Its import skips an absent id and makes each member no
  live entity holds, wiring parents by id. A zone resident before its grant
  arrived gets the same (`ApplyZoneAccount`) just before the client
  acknowledges it. The account stays current while the peer holds the zone:
  each frame in which an identified entity was made, destroyed or changed
  partition (`PersistentEntityIndex::Changes`), the authority computes again
  the account of each zone whose partition it happened in
  (`PersistentEntityIndex::ChangedAt`; every other zone's is reused), compares
  each held zone's account with what the peer was told (its scope entry's
  `Accounted`) and sends what changed (`PublishZoneAccounts`,
  `NetZoneScopeVerb::Account`): the absent ids as they now are, the members
  that arrived, and the ids of members it was told of that have left
  (`ZoneAccount::Left`). The client replaces its absent ids, replaces its
  members by those (a member that left is dropped, so an import never makes a
  member the zone no longer holds), and, if
  the zone is resident, removes the absent entities replication has not bound
  (a bound one is the snapshots' to move or destroy) and makes the members. So a client neither remakes what the authority
  destroyed or moved away, nor lacks an authored entity that a late join, a
  return to the holding zone, or a push from a room it does not hold puts
  there.
- **What no grant gates.** The persistent partition and any resident zone
  outside scope control (a scene level loaded whole) are held by every peer for
  the session. Scope control is the world manifest's zones on both machines
  (`NetZoneStreaming` sets it on host and client alike; none without a
  manifest). The persistent partition is always sent. A zone outside scope
  control is sent to a peer once that peer has said it holds it: the client
  sends a `ZoneAck` for each such zone once it is resident
  (`AcknowledgeResidentZones`), and the authority records it
  (`NetZoneScope::ConfirmUngated`) instead of refusing it as ungranted. So a
  client still loading the level, or one that never loads it, is not sent what
  it cannot hold, and its acknowledgements go on. A client that lets such a
  zone go while the authority keeps it is still sent it until the authority
  lets it go too; both do so together when the level changes. These zones are
  accounted the same way from the moment a peer joins:
  the persistent partition under `kWorldSceneZone` with the world scene's
  scope (`RuntimeWorld::PersistentStateScope`, which `LoadedLevel` sets), so a
  world scene's destroyed entities are absent and an authored entity carried
  into the partition (by an attachment) is a member. A member is any authored
  entity the partition holds that its scope did not author, so a move no record
  names is still one; its payload then has no origin. Whether an id is level
  content rather than a prefab's own is a lookup
  (`ZoneStateStore::IsZoneAuthored`: every id a zone import authored, or made
  as another zone's member, since the store was cleared), so no record is read. The client's world-scene
  or scene-level import reads the account under that zone, and an update is
  applied to the partition at once.
- **Only the authority captures.** A client records no destroyed set of its
  own: it cannot tell an entity destroyed from one it stopped being told about.
  The account is its only word on what is absent.
- **Limit.** A grant or account verb is fitted to `kNetZoneAccountBudgetBytes`,
  a quarter of the reliable window (about 9.5 KB), so it never waits for the
  whole window to drain and leaves room for the reliable traffic it shares. It
  keeps its absent ids and the ids of members that left first, then members in
  id order; a first member larger than the budget goes alone, in a message up
  to `kNetMaxReliableMessageBytes`. Members left out are owed: the next account
  pass sends them, one message a zone a peer a frame, with nothing else having
  to change, and the client's import may run before they arrive. A member no
  reliable message can carry, or one that could not be written, is refused:
  counted and never owed, so it costs one pass, not one a frame. Absent ids
  left out are not sent again and the peer's import makes those entities; that
  takes more than a thousand destroyed or departed entities in one zone.
  `ReplicationRuntime::AccountTotals` holds the session's absent ids left out,
  members sent late and members refused; `net_zones` prints them, and the host
  logs once each time ids are left out or members refused.
- **Revoking.** An entity the peer was told stands in a revoked zone is
  forgotten for that peer, not destroyed: the client holds it in the zone's
  partition, so unloading the zone takes it. A client that keeps the zone
  (lingering, or for its own reasons) unbinds everything replication bound
  there when the revoke arrives (`ReplicationRuntime::ApplyZoneScope`). What its
  own import made and replication only recognised by authored identity stays,
  unbound; everything else (a spawn, another zone's member the account made)
  is destroyed, since nothing will ever name it again. The next grant's account
  then removes what is absent by then, makes the members the zone holds, and a
  snapshot binds what stayed by authored identity, so nothing destroyed or moved
  out while the zone was ungranted survives the grant. An entity moved into a
  zone the peer does not hold is still destroyed for it. While a zone stays
  loaded ungranted, what its import made stands where it was last told.
