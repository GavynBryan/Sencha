# Hunting through zones that are not loaded

A hunter keeps after its quarry while the zones between them are not loaded. It
moves quickly there, ignoring what stands in those rooms, and becomes a live,
simulated entity again once it reaches a loaded zone. The approved design is
`docs/plans/zone-membership-execution.md` §3.8; this page describes what is
built.

## What a hunter is

`ZoneHunt` (`zone/ZoneHunt.h`, `sencha.zone_hunt`) is authored on the
character: `Speed`, in metres a second, is how fast it covers the distance from
dock to dock through zones that are not loaded. Zero, the default, is its own
top speed: the traits rules say it (the engine's reads `ResolvedMovementTuning`'s
`MaxSpeed`), so a stalker hunts as fast as it runs unless content says
otherwise. Nothing else in an entity's
state says that it keeps going when its zone unloads, and only stalkers want
it, so it is opt-in. A `ZoneHunt` also lets the character cross zones exactly
as `CrossesZones` does (`MayCrossZones`, `zone/CrossesZones.h`): through docks,
and routed through them by navigation.

A hunter in a zone that is not loaded is its record and nothing else
(`docs/zone/membership.md`, "Saves"):
- an authored hunter is its origin's `moved` pointer and the holder's `moved`
  member;
- a run-time hunter (`KeptWithZone`) is its holder's `gained` member, written
  whole or from its source.

So a hunt needs a game that keeps level state (`SavedGames::KeepLevelState`).

## Starting

A hunt starts when the zone a hunter is in detaches with its state captured,
while its entities are still alive (`ZoneHuntTravel::Start`, in
`FramePhase::ZoneResidency` before the detach is processed). It starts only
when its quarry rule names a subject some focus follows:
- The quarry rules in `ZoneRules` (`docs/zone/membership.md`, "Rules other
  modules give") are asked with the hunter and every focus's subject. A game's
  rule is asked first: it may name any subject, answer that the hunter does
  not hunt, or leave the answer to the engine's default, which is perception
  memory: of the focus subjects, the one in the hunter's `ObservationMemory` it
  observed most recently (`FreshestRemembered`).
- The hunt keeps the quarry by its persistent identity (minted for it if it
  had none), never by the focus source that follows it, so it finds the quarry
  again wherever and however that one comes back: a restored body keeps its
  identity, and a peer's body that another focus source comes to follow is
  still found. A hunter already on a hunt (made in a zone that does not think,
  below) whose rule now names nobody goes on after the quarry it had. A hunter
  with no quarry stays where it was left, as its record, and the step logs that
  at info level.

A hunter that is authored and at home in that zone is first held by the zone as
its own member (`ZoneStateStore::HoldAtHome`): its pointer names its own zone,
and the capture writes it `moved` rather than as a change. That is the record
that can leave while the zone is away.

What hangs off a hunter and what it holds go with it:
- Each descendant (`Parent`) gets a record that names its parent's id: an
  authored one at home is held as a member like the hunter, and a run-time one
  is kept (`KeepWithZone`), which writes it `moved` without an origin, with its
  parent ("What moved", `docs/gameplay/saves.md`).
- The records the hunter and its parts hold leave their authored identity
  (`LeaveAuthoredHeldRecords`), as when they follow a holder into another zone,
  so the zone's `held` list keeps them as its run-time records.

The start is refused, with a warning naming the hunter and the reason, for a
hunter:
- with lifetime `at_detach`, whose record goes when its zone unloads;
- that nothing keeps (no persistent id, not authored by or held in the zone,
  not `KeptWithZone`), or in a game that keeps no level state;
- that is a child, which goes where its parent goes;
- with a part another zone authored that this zone does not hold;
- whose speed is not positive.

## Travelling

`ZoneHuntTravel::Advance` runs once a frame in `FramePhase::ZoneResidency`,
after residency processing, on the authority, on the owner thread. It advances
every hunt of the loaded level by the simulated time since its last run (ticks
of the simulation clock times the fixed step), so a pause stops hunts and the
same ticks give the same hunt. Hunts go in holder zone order, then id order.

The loaded level is the world scene's, else that of any resident zone, so a
world without a world scene hunts as well.

The `hunting` list (`kHuntingZoneList`) lives in the holder's record: each
entry is the hunter's id, the dock it is heading for, the seconds left to it,
its speed, its lift, its profile, its quarry's persistent id and where its
root stood when it started or last went through a dock. Travel times read only
the entry; a record is read and rewritten only when the hunter goes through a
dock. For each hunt:
- If the hunter is alive in a zone that thinks (Logic), or in the persistent
  partition, the hunt ends there and it is told whom it hunts (below).
- If it is alive in a zone that does not think (resident with no Logic: a
  zone ranked past the thinking hops, one held only by a radius, one
  lingering), it goes on live: it waits there the time the distance to the
  next dock takes at its speed, then `MoveEntitiesToZones` takes it into the
  zone beyond, if that zone is resident, and `PlaceEntity` stands it at the
  landing. It waits at the dock while the zone beyond is not resident; if
  its own zone unloads meanwhile, the hunt starts again from its record. A
  character in a zone that does not think cannot move itself, so a hunt that
  ended there would leave it frozen for as long as the player stayed put.
- While its holder zone is loading or loaded and it is not alive, the hunt
  waits: that zone's import makes its record (or drops it, with an error). A
  load that is cancelled lets the hunt go on.
- With no dock chosen, it chooses the first dock on the way to the quarry's
  zone through the fewest docks (`FirstDockToward`, `zone/DockRoute.h`, the
  one route search navigation shares; it keeps demand's graph-boundary rule
  and reads no gate). The quarry is found by its identity, and its zone is the
  one the shared zone rule (`ZonePartitionOf`) gives, else that of the focus
  that follows it. The time to the dock is the straight distance from where it
  stands to the dock's middle, over the speed. No way to the quarry leaves it
  waiting.
- A quarry that is not alive while some focus has a subject is gone (its
  player left, or came back as a body with another identity): the hunt ends
  with an info line naming the hunter and the quarry, and the hunter stays
  where it is, as its record. While no focus has a subject, as while a
  restored body is still spawning, the hunt waits.
- When the time runs out, it goes through: its record moves from the holder
  to the zone beyond (`ZoneStateStore::MoveMember`), with its rotation
  unchanged. Every member of the holder whose parents lead to the hunter goes
  with it, in its parent's frame, and so do the `held` records the party holds
  and what those hold (`ZoneStateStore::MoveHeld`, read through
  `SavedHolderOf`). The landing rules in `ZoneRules` say where it stands, so
  the zone layer reads no navigation. They are given the hunter's traits,
  which the traits rules read from the live hunter when the hunt started and
  the hunting entry keeps: the engine's are its own navigation profile
  (`NavAgent`) and its lift, the height of its root above its feet (its
  capsule). The engine's landing is `NavDockArrival`, the one arrival
  navigation's dock legs use: on that profile's floor beyond the dock, raised
  by the lift, or a step past the dock's middle when the zone beyond is not
  loaded, has no navigation or lacks the profile. With no landing rule
  registered it stands at the dock's middle. An authored
  hunter's pointer is moved with it (R1's write, applied to a record); both
  zones' records change while neither is loaded. Time left over carries into
  the next hop, up to eight hops a frame.
- If the zone it reached is resident, the hunter is made there now, by the
  function a zone's import makes its gained members with
  (`MakeZoneGainedMembers`), with its parts and the records they hold: live,
  standing at the dock it came through. One written from its source is asked
  of the spawn service. If the zone thinks, the hunt ends; otherwise it goes
  on live, as above.
- If the zone it reached is loading, its import makes it there, and the hunt
  goes on or ends by the zone's thinking as above.

## Arriving

A hunt that ends with its hunter in a zone that thinks hands the quarry to it
through the `HuntHandOff` rules in `ZoneRules`, a game's first; the first that
acts ends the asking. The engine's (`zone_rules/`) tells it the way perception
and navigation already would: it remembers the quarry where it stands now
(`RememberObservation` into its `ObservationMemory`), and an agent with a
`NavAgent` is sent after it (`RequestNavigation`, following the entity), so it
navigates through docks like any agent that may cross
(`docs/navigation/runtime.md`, "Through docks"). Decision content reads that
memory as a fresh sighting, and if the hunter's zone unloads again later, the
engine's quarry rule finds the quarry in it and the hunt starts again.

A hunter made in a resident zone is an ordinary moved member of it: its next
capture writes it, it crosses docks by the membership step, and a client is
told of it by the zone's account (`docs/zone/membership.md`, "Client sync").
Its member and its hunting entry say whether it replicated, so one that
replicated goes on replicating (`docs/gameplay/saves.md`, "What moved").

## Saves

The `hunting` list is saved with its holder's record for a hunter whose
lifetime is `never`; an `at_restore` hunt goes on across unloads but not into a
save. A restore resumes each hunt from the dock it was heading for with the
time it had left, after the same quarry by its identity. A hunter that was
live in a zone that did not think is made by that zone's import and goes on
from there, and is told whom it hunts when it reaches a zone that thinks. The list is additive: the container stays format 2, and an
older build carries it unread.

## Limits

- A record moved into a zone that is not loaded stands at the dock's middle,
  since no floor is known there; a character made there by the zone's import
  falls onto it.
- Links have no positions, so a hunt, like navigation, goes through docks
  only.
