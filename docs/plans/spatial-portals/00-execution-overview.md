# Spatial Portal Execution Suite

Status: approved execution plan, revision 2 (2026-11-27), written against `main` at
`fbe262a3`. The owner approved implementation as written on 2026-11-27, which rules D2,
D14 and D15 as recommended. Stages 1 and 2 are in progress.

Corrected 2026-11-28: landmark carry (`LevelCarry` and its keep-with-zone path) is
removed, and areas of one game are zones of one world. How an entity changes zone, by
dock or by link, is the zone membership specification, `zone-membership-execution.md`
(proposed 2026-11-28, awaiting owner approval). This suite cites it by section and does
not restate it. Stage 1 merged as PR #230 and Stage 2 as PR #229.

Amended 2026-12-08 (owner): links made during play are in scope, and physics bodies
must cross on the same foundation as characters. An aperture therefore gets a local
collision set, built at run time when its link becomes active (D6, `04` section 7),
and Stage 15 creates links during play (D5). This replaces the contact filter the
2026-12-07 amendment of D6 described: Jolt's character controller rejects a contact
only by body and sub-shape, with no position, so it cannot split one wall.

This revision supersedes the suite on `origin/agent/spatial-portals-plan` (`7c47ea8c`,
2026-07-22). That suite was written before the unified runtime merged and assumed
contracts by name. This one is written against what merged. Section 3 lists what
changed and why.

A spatial portal is a pair of linked planar apertures. Looking into one shows the space
in front of the other. Moving through one continues in front of the other with position,
facing and velocity carried through one rigid mapping. Rooms that could not coexist in
ordinary space are authored at separate coordinates and joined this way. The suite adds
no dimension, space id, alternate world or second simulation.

"Portal" is the designer-facing word and the name of this folder. Engine identifiers use
the mechanism names in section 4, because "portal" already means a navmesh polygon edge
in `engine/include/navigation/tooling/NavMeshSnapshot.h` and was retired as a
world-partition term.

`CLAUDE.md` is binding. Where this suite and `CLAUDE.md` disagree, `CLAUDE.md` wins and
the suite is corrected in the same change.

## 1. Product boundary

### 1.1 v0.1: walk through, see through

1. Two linked, static, rectangular apertures, in one zone or two.
2. A nonrecursive view of the linked side through each aperture, correct at any angle
   and distance, clipped at the exit plane.
3. Character traversal on upright links (section 5, D4): position, facing and velocity
   carried through, straddling, stopping halfway and backing out.
4. The same traversal predicted on the owning client and replicated to other clients
   without a visible path between the apertures.
5. First-person and orbit cameras behave correctly at and across an aperture.
6. Particles are visible through an aperture and continue through it.
7. Traces and simulated projectiles continue through an aperture for one hop.
8. Same-zone navigation routes through a link.
9. A destination that is not ready refuses traversal safely and shows a fallback surface.
10. Counters, debug draw, deterministic tests, golden images and benchmark runs.

### 1.2 v0.2: things pass through

1. Dynamic rigid bodies cross by centre of mass, with pose and both velocities carried.
   While a body straddles it collides with the aperture's local collision set, so it
   rests on and slides along both sides' static geometry. No coupling: moving things
   on the far side do not feel it until it has crossed.
2. A renderable straddling an aperture draws clipped on both sides, skinned meshes
   included.
3. Zone-owned entities change zone when they cross and stay there across save and load.

### 1.3 v1.0: one body in two places, and light

1. A rigid body straddling an aperture collides on both sides as one mass.
2. Baked direct light and probe rays cross static links.
3. Dynamic point and spot lights, shadowed, cross visible links.

### 1.4 Not in this suite

- Recursive views in v0.1. A portal seen through a portal showed the fallback
  surface; nested views have since landed (`docs/renderer/linked-views.md`,
  "Views inside views"), so D7 no longer covers views.
- Endpoints that move while linked, scaling links, mirrored links. Moving one is
  removing a link and making another (Stage 15).
- Cutting the drawn wall. Collision is cut around an aperture (D6); what the player
  sees there is the composite surface.
- Character traversal of links that change which way is up (deferred, section 9).
- Sight and hearing through a link for AI (deferred, section 9).
- Cross-zone navigation through a link. It waits on the cross-zone planner
  (`docs/deferred.md`, "Cross-zone orders").

### 1.5 Links made during play (owner, 2026-12-08)

A game can make and remove a link while it runs: a player places an aperture on a
wall and it joins another. Stage 15 delivers it. Nothing before Stage 15 may assume a
link existed when the level was cooked, apart from baked light, which stays an
authored-link feature (`05`).

## 2. Owning invariant

> One link owns two endpoint references. Every consumer of a link reads one resolved
> record: one rigid mapping in each direction, one aperture rectangle per end, one
> plane-side convention and one stable link identity. No consumer rebuilds any of it,
> and no operation follows more than one link.

A second invariant carries the transfer:

> Moving an entity discontinuously is one operation with one owner. It transforms or
> resets every piece of spatial state the entity holds, advances the entity's
> relocation serial, and records the mapping. Link traversal and any later teleport call
> that operation. A link crossing changes the entity's zone through the zone membership
> transfer after relocating, not through the operation (`zone-membership-execution.md`
> §3.3).

## 3. What changed from revision 1

| Revision 1 assumed | What is on `main` | Consequence |
|---|---|---|
| `StableEntityRef { ZoneId, PersistentEntityId }` with resolution epochs | `PersistableRef { EntityId, PersistentEntityId }` (`engine/include/world/identity/PersistableRef.h`), ids unique across the world, one `PersistentEntityIndex` per `World` | Use `PersistableRef`. No epochs: a dead generational `EntityId` is the staleness check. Partition-slot aliasing cannot happen and its tests are dropped. |
| A new relationship entity type | `WorldLink` with `LinkKind::Teleport` (`engine/include/zone/WorldConnectionComponents.h`) already lives in the world scene and already feeds streaming demand | The link is a `WorldLink` that gains two endpoint references (D2). |
| Portal demand built on participation leases | Links are demand edges in `ComputeZoneDemand`; the linked zone is a one-hop neighbour. Leases exist in `WorldPartitionRuntime` but have no production holder, no denial signal and no forced-teardown wiring | Demand comes from the existing edge. Leases are used only to pin a straddle, and their gaps are closed as general work when first used. |
| A portal-specific transfer | `LevelCarry::Arrive` placed, turned velocity, rezoned, snapped history, cleared perception memory and reissued navigation orders for entities carried across a level change. The owner removed landmark carry on 2026-11-28 | Stage 2 extracted that work as the relocation operation before the removal. Its rules stay; link traversal is its first caller (D10). Zone change goes through the membership transfer, shared with docks (D12). |
| A migration journal read by physics | `World::MoveEntityToPartition` records `EntityPartitionMove` for registered followers (attachments, held records). Physics reconciles by partition set and keeps a body moved between two active zones | No journal work. One missing test: a character mover moved between active zones. |
| `PhysicsScene` with record families, angular impulses, constraints, contact hooks | `PhysicsStepSystem` owns `PhysicsWorld`, `RigidBodyBinding`, `CharacterMoverPool`. The facade has velocity get and set, `TeleportBody`, `WakeBody` and a one-way driven-pose drive. No impulses, mass, inertia, centre of mass, motion quality, contact listener or per-pair filter | Coupled bodies need a facade stage first (`04`, Stage 9, built by `docs/plans/physics-overhaul.md` Stage 1). v0.2 adds an uncoupled tier that needs none of it. |
| Extraction and one forward pass per frame extended in place | The runtime frame has one camera, one `RenderQueue`, one light set (`DefaultRenderPipeline`). The editor already draws several views through `FrameComposition` and `RenderTargetStore` | The runtime adopts `FrameComposition`; a linked view is a second view (`03`). |
| A clip plane in shaders | No clip distance anywhere; `shaderClipDistance` is not enabled on the device | Views use an oblique near plane. Straddling meshes need the device feature (`04`). |
| Stable render keys from persistent identity | `RenderEntityKey { Scope, EntityId }`; runtime `Scope` is 0 | Synthetic representations set `Scope` from the link id and side. Keys are session-stable, not load-stable. |
| World cook resolves links before zone bakes | `CollectWorldCookInput` already loads every zone and exchanges "halo" triangles between zones. Lights never cross zones | Light transport extends the halo exchange (`05`). |
| Inspector pickers for endpoint references | No entity-reference property kind; the one hand-written picker lists the focused document only | An entity-reference property kind is a prerequisite general mechanism (`01`). |
| One undoable pair command | A focus change clears the command stack; a composite command can write two documents without changing focus (`MoveEntitiesToZoneCommand`) | The pair command runs from world-scene focus (`01`). |
| Not mentioned | Replication, prediction, the orbit camera, particles, projectiles, navigation links, perception, saves | New document `06`. |
| "No em dash" rule | Not in `CLAUDE.md` | Dropped as a rule. |

Facts in this table were read from source at `fbe262a3`. Each stage begins by rereading
the ones it depends on (stop condition 12).

## 4. Vocabulary

Names are provisional. Ownership is not.

| Term | Meaning |
|---|---|
| link | A `WorldLink` entity in the world scene with both endpoint references set. |
| aperture | An entity carrying `LinkAperture { Vec2d HalfExtents }`. Its transform is the frame. |
| mapping | The rigid transform from one aperture's space to the other's, with the half turn. |
| resolved link | The immutable record for one link while both apertures are resident. |
| `ResolvedLinks` | World resource publishing the ordered resolved records. |
| relocation | The one operation that moves an entity through a rigid mapping. |
| `RelocationSerial` | Per-entity counter advanced by every relocation, replicated. |
| linked view | A second scene view drawn from the main camera carried through a mapping. |
| crossing record | Transient state for one entity overlapping one aperture. Never serialized. |
| local collision set | One static collision body per aperture of an active link: the static geometry around the aperture with the rectangle's prism cut out behind the plane, joined to the far side's geometry carried through the mapping (D6; `04`, section 7). |

## 5. Pinned decisions

Decisions marked **owner** change scope or a persisted format. The owner accepted each
recommendation on 2026-11-27.

### D1. One world, disjoint coordinates

Linked rooms are authored at coordinates that do not overlap. There is one Jolt world
and no space id, so two co-resident zones whose geometry shares coordinates would
collide with each other. World validation rejects a link whose two zones have
overlapping content bounds unless the zones are also dock-adjacent.

After a traversal, the destination zone comes from the link, never from position
(`ResolveZoneAt` picks the smallest containing bounds and is ambiguous by design).

### D2. The link is a `WorldLink` (owner: additive format change)

`WorldLink` gains `EndpointA` and `EndpointB` as `PersistableRef`, null by default. A
link with neither set is today's demand-only link. A link with exactly one set is
invalid. `LinkKind` gains no value: a teleport link with endpoints is a spatial one.

The `WLNK` scene chunk and the cooked `LinkEndpoint` gain fields. The change is
additive, old data loads unchanged, and it gives links the positions that
`world.reachable` reports as missing today. Endpoints do not store a partner, a link
id, a matrix or a zone.

### D3. Endpoint uniqueness is validated globally

One aperture belongs to at most one link. Cook and runtime both check.

### D4. Rectangular rigid apertures; characters need upright links

Apertures are rectangles under translation and rotation at unit scale. A link is
*upright* when its mapping keeps world up. Any valid link carries views, particles,
traces, bodies and light. Only upright links carry characters, because
`LookOrientation` is yaw and pitch about world up and the character capsule never
tilts. A non-upright link is a solid boundary to a character and is reported at cook.

### D5. Endpoints are fixed while linked; links may be made during play (owner)

An aperture does not move while its link is active. A game may make and remove links
while it runs (Stage 15); moving an aperture is removing its link and making another.
Everything keyed to a link is built when the link becomes active and dropped when it
stops being active, from `ResolvedLinks`' transitions, so an authored link and one
made during play take the same path. Baked light is the one exception: it needs the
link at cook.

Amended: the first revision kept links authored-only through v1.0. The owner ruled
that an engine people build their own games on has to allow placed portals.

### D6. Authored openings; nothing required behind them (owner)

The wall opening is authored geometry. What lies behind the aperture plane is the
designer's choice: a flush wall, a recess or open space all work.

Each aperture of an active link has a local collision set (`04`, section 7): the
static geometry around it with the rectangle's prism cut out behind the plane, joined
to the far side's static geometry carried through the mapping. A character or body
overlapping the aperture collides with that set in place of the level's static
geometry, so the wall beside the opening and its rim stay solid, the opening is open,
and the far floor and walls are there to stand on and slide along. It is built at run
time when the link becomes active and never cooked (D5). The composite surface draws
with depth clamp, so nothing behind the plane shows from the front (`03`, section 8).

Amended twice. The first revision required a recess one capsule radius deep plus a
margin, validated at cook; the owner ruled that a burden on level designers. The
second split a character's contacts with the controller's contact filter and swept
the far side separately; the controller cannot reject a contact by position, the
split could not serve bodies, and the far side only stopped a move. The local
collision set is one mechanism for characters, bodies and links made during play.

### D7. One hop

Rays, traces, particles, lights and traversal follow at most one link per
operation. A particle or body may cross again on a later step. Views were in this
list for v0.1; they now nest to `render.linked_views.max_depth` within one
budget a frame (`docs/renderer/linked-views.md`).

### D8. One active link per body

### D9. No duplicate gameplay entities

Clipped render representations are render-domain data. Physics proxies are backend
records. Neither is an entity.

### D10. One relocation operation

Link traversal does not get its own transfer code. The relocation operation in `02`
owns it. It was extracted from landmark carry, which the owner has since removed, and it
never changes a storage partition: zone membership removed `RigidRelocation::Partition`,
so a zone changes only through `MoveEntitiesToZones`. Zone membership's `PlaceEntity` is
the same operation without a mapping and runs the same backend mirrors
(`docs/zone/membership.md`, "Placement"); link traversal (Stage 3 here) is its caller
with a mapping. Each component that holds world-space state registers how it relocates,
so a later component adds an entry instead of editing the operation.

### D11. Each side lights its own half

### D12. Zone migration keeps identity and is the zone membership transfer

A link crossing changes zone through the same transfer, followers, saved record and
crossing rule as a dock crossing: `RelocateEntity`, then the membership transfer, with
the destination zone taken from the link (`zone-membership-execution.md` §2, "One mechanism
or two"; §3.3; §3.4; saved record §3.6). There is no link-specific migration. Who may
change zone is the spec's rule, so characters cross into another zone only with
`CrossesZones`.

### D13. Budgets come from measurement, limits are stated up front

No millisecond budget is invented. Every cap this suite adds (linked views, target
bytes, crossing records, linked emitter states, transmitted lights) states its number,
its overload behaviour and its counter in the same change, has a boundary test, and is
recorded in `docs/renderer/constraints.md` or the owning subsystem document.

### D14. Replicated from the first traversal (owner)

Character traversal lands with its replicated behaviour, not after it. The crossing runs
inside the shared character tick so prediction replay reproduces it. Recommendation:
accept. Retrofitting touches the same step function, command format and interpolation.

### D15. An uncoupled body tier before coupling (owner)

Revision 1 refused transform snapping as rigid-body physics. That stands for v1.0. v0.2
adds bodies that cross whole, by centre of mass, as a named tier. Amended: a straddling
body collides with the aperture's local collision set (D6), so it needs no free depth
behind the plane and rests on both sides' static geometry; the tier's stated limit is
that moving things on the far side do not feel it until it has crossed. Coupling
removes that limit.
It delivers crates and props through portals without the coupling work.

### D16. Stage-sized changes, no stacked branches

Each stage is one branch off `main`, buildable, tested and revertible. A stage that
depends on unmerged work waits for it or is folded into it.

## 6. Document map

| Document | Owns |
|---|---|
| `00-execution-overview.md` | Scope, invariants, decisions, stage order, gates, stop conditions. |
| `01-link-data-and-authoring.md` | `WorldLink` endpoints, `LinkAperture`, resolution, cook, validation, editor. |
| `02-relocation-and-character-traversal.md` | Geometry kernel, relocation operation, relocation serial, character crossing, demand. |
| `03-linked-views.md` | Runtime frame composition, linked view extraction, targets, clipping, composite. |
| `04-crossing-entities-and-rigid-bodies.md` | Uncoupled bodies, clipped representations, facade prerequisites, coupling. |
| `05-light-transport.md` | Baked direct, probes, dynamic lights and shadows through a link. |
| `06-replication-and-presentation.md` | Prediction, replication, cameras, particles, traces, navigation, perception, saves. |
| `07-validation-stress-and-profiling.md` | Fixtures, adversarial matrices, counters, benchmarks, evidence. |
| `08-orientation-and-gravity.md` | Characters through links at any orientation, gravity per entity, view righting (stages 16A to 16F). Replaces D4's upright rule for characters when 16E lands. |

## 7. Stage order

| Stage | Delivers | Document |
|---|---|---|
| 0 | Owner rulings on D2, D14, D15. Fixtures. Zero-link baselines. | `07` |
| 1 | Geometry kernel. `LinkAperture`, `WorldLink` endpoints, `ResolvedLinks`, cook, validation, authoring, debug draw. | `01`, `02` |
| 2 | Relocation operation. `RelocationSerial`. History that presents a relocation correctly. Merged (PR #229); its partition move is removed by zone membership Stage 3. | `02` |
| 3 | Character traversal on one machine: crossing in the shared tick, straddle, refusal, focus, demand. | `02` |
| 4 | Linked views: runtime `FrameComposition`, targets, oblique clip, composite, sky per view. | `03` |
| 5 | Replicated traversal: serial on the wire, interpolation, command frames, replay. | `06` |
| 6 | Presentation and gameplay consumers: orbit camera, traces and projectiles, navigation links. | `06` |
| 6P | Particle compatibility: particles drawn per view, particle crossing, attached emitters. | `03` section 4.2, `06` section 4 |
| 6C | Local collision at apertures, built at run time; characters use it; the recess probe is deleted. The composite surface is drawn with depth clamp (done). | `04` section 7, `02` section 3.5, `03` section 8 |
| 8 | Clipped representations of meshes reaching through an aperture, from one geometric table built before extraction (amended: no per-kind crossing records), with exits of one-way links recorded at the crossing funnel: device clip distance, fragment discard where it is missing. Done. | `04` |
| | **v0.1 complete** | |
| 7 | Uncoupled body transfer on the local collision set. Zone migration for zone-owned entities through the membership transfer. A body straddles in Stage 8 once it carries transform history; nothing is published to it. | `04` |
| | **v0.2 complete** | |
| 9 | Physics facade prerequisites. | `04` |
| 10 | Coupling investigation, two candidates, one deleted: how moving things on the far side feel a straddling body. Static geometry is already settled by Stage 6C. | `04` |
| 11 | Coupled bodies. | `04` |
| 12 | Baked direct and probe transport. Done. | `05` |
| 13 | Dynamic light and shadow transport: unshadowed images first, then shadowed. | `05` |
| 14 | Hardening: teardown, caps, sanitizers, sweeps, documentation. | `07` |
| 15 | Links made during play, in three slices: groundwork; making, removing and placement; replication and saves. | `01` section 9 |
| 16 | One owner for gravity (16.0); links at any orientation; gravity per entity; view righting (16A to 16F). Before Stage 15's making and placement slice (owner), so a link can be placed on a floor. | `08` |
| | **v1.0 complete** | |

Stages 1 and 2 have merged (PR #230, PR #229). Stage 2 resolved the `docs/deferred.md`
entry "Presentation consumers observing a teleport", which the next particle phase was
waiting on.

The particle system is being built at the same time. Stages 1 to 6 are written to
avoid particle code, so they proceed now. Stage 6P is everything that touches it and
starts once the particle runtime is on `main`. Stage 4 leaves the particle draw bound
to the main view only, and says so in its handoff.

Stages 13, 15 and 16 do not depend on 7 or 9 to 11, save 16F. Stage 15's groundwork is on
`main`. Stages 13 and 16 run at the same time, each on its own branch. Stage 15's remaining
slices follow 16D, so that a link placed during play works on a floor from the start.

## 8. Merge gates

**Link.** A link holds exactly two references or none. An aperture has at most one link.
Unresolved because a zone is not resident is distinct from malformed. Nothing authored,
cooked or saved contains an `EntityId` or a storage partition id.

**Relocation.** One operation, and every discontinuous move calls it. A link crossing
changes zone only through the membership transfer, never through the operation. Every registered component
relocates or resets; an entity holding an unregistered world-space component is refused
with its name. The serial advances exactly once per relocation.

**Traversal.** Authority, owner replay and a recorded serial run produce the same tick
and the same pose. Backing out never relocates. A refused crossing leaves the character
outside solid geometry.

**View.** With no resolved link in the visible set there is no linked view, target,
pass or allocation. View count and target bytes are capped; the cap drops the lowest
ranked view to the fallback surface and counts it. The backend never queries ECS.

**Replication.** A remote entity is never drawn between two apertures. The owner's
facing matches the authority's after a mispredicted crossing.

**Physics.** Jolt stays behind `physics_isolation`. Coupled mass and inertia are counted
once. Migration between active zones never recreates a body. A link with no local
collision set is a solid wall and refuses crossings by name; nothing collides with a
set whose link is not active.

**Lighting.** No light around the aperture. Either side's occluders block. Identical
input bakes identical bytes.

**Performance.** The zero-link path is inside measured noise for CPU, GPU and
allocations. Cost follows visible linked content and active crossings, never total
resident content. `scripts/bench_particles.sh` and the render A/B bench pass without
dropped work.

## 9. Deferred, with triggers

Each is added to `docs/deferred.md` by the stage that creates it.

| Deferred | Created by | Trigger |
|---|---|---|
| Characters through non-upright links | Stage 3 | A general up-axis facing model for `LookOrientation` and the character capsule. |
| Sight and hearing through a link | Stage 6 | The first authored encounter that needs an agent to perceive through one. |
| Runtime open and close of a link | Stage 1 | The first content that gates a link. Generalise `DockGateBinding` to links, not a second gate. |
| Cross-zone navigation through a link | Stage 6 | The cross-zone planner. Links have positions from Stage 1. |
| Linked views in Kyusu viewports | Stage 4 | The first level whose layout cannot be judged from the aperture overlay and PIE. |
| Curved-path crossing within one step | Stage 3 | The existing "Continuous sensor trajectories" trigger; solve it once there. |

Resolved by this suite: "Presentation consumers observing a teleport" (Stage 2).
Unblocked by this suite: the `Unconsidered` world links in `world.reachable` (Stage 1).

## 10. Stop conditions

Stop and ask the owner when:

1. A public SDK or game-module ABI change becomes necessary.
2. A persisted or cooked format needs a change that is not additive.
3. The relocation operation would need a branch for one particular caller, or link
   traversal needs it to change an entity's zone, or needs a zone change other than the
   membership transfer (`zone-membership-execution.md` §3.3).
4. A link would need to become streaming policy inside `WorldPartitionRuntime` beyond
   the demand edge it already is.
5. Straddle pinning cannot be expressed with participation leases once their gaps are
   closed.
6. Runtime `FrameComposition` adoption changes a golden image with no link present.
7. An endpoint that moves while linked, scaling, or cutting the drawn wall becomes
   required.
8. Jolt cannot supply static triangles, per-body collision filtering or impulse
   information behind backend-free types.
9. Neither coupling candidate clears its rubric.
10. A stage needs a lock, raw thread, `std::async` or third worker lane.
11. A test is being rescued by a wider tolerance, a sleep or a replaced snapshot.
12. A fact this suite states about `main` is no longer true.

## 11. Definition of done

v0.1 is done when a player in a two-client session walks through a same-zone and a
cross-zone link in both directions, one of them an aperture set flat on a wall with
nothing behind it, sees the far side correctly before and after, stops
halfway and backs out, is seen by the other client arriving without a streak, is drawn
cut at the aperture plane on both sides while straddling, fires a projectile and a
particle burst through, and is followed through by a same-zone
navigating agent; and when the zero-link baselines are unchanged, every cap has a
boundary test, and `ctest --preset dev` passes.

v0.2 is done when a crate pushed off a ledge falls through a floor-facing aperture and
lands on the far side, draws on both sides while it straddles, belongs to the far zone
afterwards, and is still there after save and load.

v1.0 is done when a long pole jams diagonally in an aperture and can be pulled back out,
a baked room lights its neighbour through the opening and nowhere else, a moving
shadowed light does the same, and the adversarial matrix and sweeps in `07` pass.
