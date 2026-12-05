# Held records

A held record is an entity owned by another entity, its holder, or by the world.
A counter is one (`docs/gameplay/counters.md`); an inventory entry is another
(`docs/gameplay/inventory.md`), and an entry that is a container holds records
of its own.
The relation is one component and one index, so everything that is "a keyed
record owned by a holder" is saved, replicated, ordered and cleaned up the same
way.

| Piece | Where | What it does |
|---|---|---|
| `Held` | `world/held/Held.h` | the relation on the record: its holder and its position |
| `HeldRecordIndex` | `world/held/HeldRecordIndex.h` | holder to records in order, record to holder, a revision per holder |
| `PlaceHeldRecord`, `HoldRecord`, `NoteHeldRecordChanged`, `SettleHeldRecords`, `ParkHeldRecords`, `DestroyHeldRecords` | `world/held/HeldRecords.h` | the World operations |
| `HeldRecordClosure`, `WriteHeldRecords`, `MakeHeldRecord` | `world/held/HeldRecordForms.h` | a record in scene form, written and made again |
| `sencha.held` | `save/HeldRecordSaves.h` | the save section (`docs/gameplay/saves.md`) |

## The relation

`Held { PersistableRef Holder; uint16 Position; }`. The holder is a
`PersistableRef`, so a record names its holder by persistent id in a scene or a
save and by entity at run time. An invalid holder is the world. Records under
one holder are listed by position, then by the order they were listed in; a
record that does not care about order (a counter) takes position 0 and keeps
the order it was held in.

`HoldRecord(world, record, holder, position?)` is how the authority puts a
record under a holder: with no position it goes after the holder's last record.
A new record is made with `PlaceHeldRecord(world, holder, values, position?)`,
which builds it already settled (its `Held`, a runtime persistent id,
`NetReplicated`, its anchor and its holder's storage partition) in one
placement, leaving the value columns the caller names to be filled with
`World::InitializeComponent`; counters and inventory entries are made this way.
When the holder's last record takes the last position (65535), the next
append first renumbers the holder's records 0..n-1 in their order, so rolling
pick-up-and-use never runs out. Only a holder that holds more records than
there are positions shares the last one: further records keep the order they
were held in, and `HeldRecordIndex::PositionsExhausted()` counts each time.

## The index

The index is kept by hooks only, never by a pass that walks records:

- `Held`'s `OnAdd` lists the record under the holder its reference resolves to.
  A reference to a persistent id nobody carries yet is *awaited*: the record is
  listed under that id and under no holder, not under the world.
- `Held`'s `OnRemove` unlists it. A replaced `Held` (a holder change, or a value
  arriving from the wire) lists the new holder before the old value is
  unlisted; each list is matched by one unlist, so the two hooks balance.
- `PersistentIdComponent`'s `OnAdd` moves records awaiting that id under the
  entity that now carries it; its `OnRemove` notes that a holder may have gone.

A holder is therefore always an identified entity on the authority:
`HoldRecord` and the settle give it a persistent id. A save names it by that
id, and its identity leaving is how the index learns it was destroyed.

Each holder has a revision that moves when a record is listed or unlisted
beneath it, or when `NoteHeldRecordChanged(world, record)` says a record
beneath it changed (a counter's value, an entry's count); it moves for every
holder up a nested chain, at most `kHeldDeepestNesting` (64) deep. A view of a
holder's records keeps the revision it was built from and rebuilds when it
moves. Revisions are stamps from one counter the index keeps, so a value is
never reused; a holder that holds nothing has revision 0 and the index keeps
nothing for it, whether it is alive or gone, on the authority or a client.

`Held` is written in place in two places only, both in `HeldRecords.cpp`, and
neither changes which entity holds a record or the order of its holder's
records, so the index stays true: `NameHeldHolder(world, record)` names the
record's listed holder by its persistent id, giving the holder one, and the
renumbering above writes each record the position the index gave it. Every
other change to a record's holder or position replaces `Held`, which runs the
hooks.

A record may also be keyed: a kind (its value component's type) and a name.
The value component's own hooks call `Key` and `Unkey`, independent of `Held`,
and `FindKeyed(holder, key)` answers the record of that key listed under that
holder, never one waiting for a holder. Counters key by their name. Keys follow
`Held`'s rule: a replaced value keys its new name before its old one is unkeyed,
and each `Key` is matched by one `Unkey`, so a value replaced under the same
name stays keyed and one renamed is found only by its new name.

Records nest at most `kHeldDeepestNesting` levels: `Depth(entity)` counts the
records from a record up to the first holder that is not one, and
`Height(entity)` the levels beneath. A user that nests records (inventory)
refuses to place one past the bound; walks up or down stop there.

## Settling

A hook cannot change ECS structure, so what follows from a hook waits for
`SettleHeldRecords`, which `RuntimeWorld` runs at the end of residency
processing every frame, before partition moves are dispatched. On the
authority it:

- destroys what a holder that is gone held, and what those records held in
  turn (a holder whose identity left but which is still alive keeps its
  records);
- settles each record listed since the last call: it gets a persistent id and
  `NetReplicated`; a record of an entity is anchored to it for relevance
  (`NetRelevanceAnchor`) and moved into its storage partition; a record of the
  world loses any anchor and lives in the persistent partition; an awaited
  record is anchored to nothing, so it reaches no peer until its holder
  arrives. `HoldRecord` settles its record at once.

Elsewhere the queues are let go: a client's records are destroyed and moved by
replication.

Records follow their holder across storage partitions through
`PartitionFollowers`: when a holder moves, what it holds moves with it, and
what those hold on the next round.

## Authored records

A record a scene authored carries an authored persistent id, which its zone
uses to tell what it made from what is gone. A record that keeps that id is
made again from content whenever its zone imports, so it may keep it only while
something carries what changed about it. Only its zone's patch can, and only in
a game that keeps level state (`docs/gameplay/saves.md`, "Level entities"):

- **Level state kept.** While an authored entity of its own storage partition
  holds it, the record stays the zone's content: spent down in place, or moved
  to another authored holder of its zone (a sword carried from one chest to
  another), it keeps its id, and the zone's patch keeps its count and its
  holder.
- **Level state not kept.** No patch is recorded, so a change in place
  (`NoteHeldRecordChanged`: a stack split or merged, a counter set) and any move
  to another holder give the record a runtime id. Otherwise the zone would make
  the authored stack again beside the 5 arrows a player took from it, or in
  place of the 5 a player put into it.

Once anything else takes it (a body, a holder in another zone, a run-time holder
such as a dropped pickup, or the world) the record has left its zone and must
not keep that id in either kind of game, or the zone would make the authored one
again beside it (after a rest, or the zone streaming back in):

- `HoldRecord` moving a record to such a holder, and a change to a record that
  may not keep its id, give a record carrying an authored id a runtime one from
  the mint, and so for what it holds, whose `Held` follows the new id;
- moving to any other holder takes the record and what it holds out of the
  spawn group they were placed with, so a guard despawning does not take a
  purse a thief now holds.

The zone then records the authored id destroyed at its next capture, and the
record is a runtime record from then on, parked with its holder's other records
below.

## Records of authored holders

A runtime record held by an authored entity (a deposit in a placed chest), or
by a run-time entity its zone keeps (`KeptWithZone`, such as a dropped pickup:
`docs/gameplay/saves.md`, "What a zone gained"), is part of how the zone
differs from its content, and is kept with it:

- **How long.** A holder's records follow the holder's lifetime, by one rule
  that detach and a save both ask (`KeepingOfHeld`): a holder never forgotten
  keeps them for good, a holder forgotten at a restore (`ZoneStateLifetime`
  until restore) keeps them only while the session lasts, and a holder
  forgotten at detach keeps nothing. A kept holder in a game that keeps no
  level state keeps nothing either, since nothing would bring it back. The
  records of an authored holder are kept whether or not the game keeps level
  state: what a chest holds is part of the world, not of a save.
- **Detach.** Before a zone's partition is destroyed, `ParkHeldRecords` takes
  each runtime record held by such a holder there. A record the zone authored
  is not taken: the zone makes it again.
  A world scene's entities are parked the same way, under the world scene's
  scope, when `LoadedLevel::Unload` destroys them, so a chest in a
  world scene keeps its contents across a level change that remembers the
  level. `ParkHeldRecords` takes the holders to look at, not a partition: a
  zone passes every identified entity of its partition, the world scene the
  entities it imported into the persistent partition.
- **Away**: each record and what it holds, to the nesting bound, is written in
  scene form (its persistent id and its entity record,
  `world/held/HeldRecordForms.h`) into the zone store under the holder's level
  and zone, and destroyed. The serializers come from `ZoneStateSerialization`,
  which `LoadedLevel` installs whether or not the game keeps level state. A
  chest away costs its bytes in the zone's record, not entities, so a session's
  live records are those of the zones loaded, and an id two levels share (a
  copied level file) never finds the other level's chest, since the store keys
  its records by level. The records of a holder its zone forgets at a restore
  are written apart and never into a save. A world that detaches a
  zone whose holders hold records with no `ZoneStateSerialization` installed
  would lose them, so `ParkHeldRecords` asserts; a zone whose holders hold
  nothing needs none.
- **Import.** Inside the zone's hidden import, once its authored entities and
  what it gained exist, each record the store holds for the zone is made in the
  zone's partition with its id and components, and the store forgets it; its
  holder is alive, so it is listed under it and settles into its partition and
  relevance. A record whose holder did not arrive (the holder was destroyed, or
  a gained member did not read) is dropped and logged as an error naming the
  holder and the count, so nothing waits for a holder that will never come. A
  record held by a gained member saved from its source waits instead, in the
  zone's partition: that holder lands a few frames after the zone, when the
  spawn service publishes it (`docs/gameplay/saves.md`, "What a zone gained"),
  and the record is listed under it then. If its spawn fails, the record is
  dropped and logged the same way; if the zone detaches first, the waiting
  record is written back into the zone's `held` list with the member.
- **A cancelled import** parks what its hidden partition holds before the
  partition goes (`RuntimeWorld::CancelZoneImport`), as a detach does, so a
  record the import made, or one that moved under a holder in it, is written
  back rather than being destroyed with it.
- **Saves** write the runtime records of resident holders that keep them for
  good, by the same rule as detach, in the `held` list of the holder's level
  and zone, so what a save holds does not depend on whether the zone was
  resident when it was written
  (`docs/gameplay/saves.md`, "Held records"); what the store holds for an
  absent zone is that list already, and a write copies it. A restore installs
  every zone's `held` list into the store, and each is made when its zone
  imports.

## Authoring

In Kyusu, a `Held` component's holder is an entity reference
(`editor/ARCHITECTURE.md`, `authoring/`) picked among the identified entities
of the record's own document, never the record itself or what it holds;
clearing it gives the record to the world, and a holder in another document
reads as not in this one. Its position is a number. A placed prefab's members name each other by that
placement's ids: `Held`'s schema declares its holder an entity reference, so
composition renames it (`docs/editor/scene-composition.md`).

## Replication

`Held` travels through a codec: the holder as a wire entity (zero for the world
or a holder the peer is not sent), and the position. Applying a snapshot
overwrites a hooked component the way `ReplaceComponent` does
(`WorldComponentSchema::SetComponentBytes`), so a client's index follows a
holder change. Both `Held` and the record's own components are
authority-materialized: a client never imports them from a scene.

A record is relevant where its holder is: a body's records reach the body's
owner only, the world's reach every peer. A client lists a record under the
world until its holder's entity reaches it.

## Saves

What a save keeps is a closure from roots: the world and the local
participant's body in `sencha.held`, and each authored holder in its zone's
`held` list; the runtime records listed under them and those waiting for a
holder, and what those records hold, to the nesting bound.
Restoring destroys every runtime record first; what content authored stays.
`docs/gameplay/saves.md`, "Held records".
