# Entity zone membership: execution specification for approval (revision 2)

Status: proposal, 2026-11-28, revised after the owner's direction the same day. Nothing here is built. Engine tree read at `5ecbd609` (claude/save-correction), plus `origin/claude/entity-relocation` (PR #229) and `origin/claude/link-apertures` (PR #230). Restated 2026-11-30 after claude/save-correction was rebased onto `main`, where PR #230 and PR #229 have merged: §0 item 9, the PR rows of §1 and §5 describe what merged. Engine-relative paths unless prefixed `LF:`. "NV" = not verified.

Owner direction folded in as decided: a monster across a doorway must not be brainless; most Loss Function enemies stay in their own zone; some stalkers follow, and a stalker can hunt through unloaded zones. Requirements taken from Resident Evil 2 (2019), second-hand: ordinary enemies stay in their rooms by design; one roaming pursuer covers the whole map, moving quickly and ignoring obstacles through rooms that aren't loaded until it is near the player. Only the requirement is used. No mechanism is copied.

Scope guard: what the zone system decides today is fused into one question: "where is the player". This spec separates it into five questions and changes only what each needs. Demand, residency, the dock and link data model, the save container and the scene format stay as they are. Each addition is listed with its size in §6.

Revision 2.1 (reviews W2, W3, W5, W7/P6, W8, A10):
- Nothing here depends on the authored `level.change` verb, kept bodies, named arrivals or `ArrivalPoint::Name`. The branch is deleting them. The engine level change remains only for death restart, save restore and the `map` command. This spec meets it only through R5: forgetting a level forgets its pointers.
- New entities join a zone by the branch's single run-time spawn rule (§3.5). This spec defines no second rule.

## 0. Decisions in one screen

1. **What is loaded:** existing demand. Unchanged.
2. **What thinks:** every zone one hop from any focus also gets Logic. That means decisions, movement, abilities and perception. Zones two hops away, zones that are resident only by radius, and lingering zones stay asleep. Mechanism: a streaming setting, `NeighborLogicHops` (default 1), beside `NeighborVisible`/`NeighborPhysics`. Its gate is a measurement against Loss Function's 144 FPS budget at 1080p on the Intel iGPU.
3. **Who belongs where:** membership is the storage partition. A crossing goes through one transfer operation, `RuntimeWorld::MoveEntitiesToZones`. What moves with an entity is decided only by the registered `PartitionFollowers`; a `Parent` follower is added. In saves, a `moved` pointer in the origin zone's record says which zone holds the entity. The holding zone keeps it as a whole `moved` member.
4. **Who may cross:**
   - Dynamic rigid bodies and in-flight projectiles cross by default.
   - Characters stay in their zone unless they carry the authored tag `CrossesZones` (stalkers). A character without the tag that reaches a dock plane is put back on its own side; the dock is the edge of its world.
   - Kinematic and static bodies never cross.
   - No new per-entity runtime state. The membership step keeps a per-tick table of where each candidate was at the last tick.
5. **How they find the door:** a dock becomes a navigation edge between the two zones' meshes. Only agents that may cross can use it. A home-bound agent asked to reach something beyond its zone gets `DestinationInOtherZone` and stops at its edge.
6. **Perception today:** sight and hearing already reach across zone boundaries. They fail at a doorway only because the monster's zone has no Logic. Decision 2 fixes that, and the perception code doesn't change.
7. **Stalkers in unloaded zones:** a stalker in an unloaded zone exists only as its save record. Hunting moves that record from zone to zone along the dock graph on a travel timer. It becomes a live entity again when its zone loads, or when it reaches a zone that is already loaded. The record shape in Stage 5 is checked against this.
8. **Client sync is in the plan.** Without it a client rebuilds entities the server has moved. This requires net protocol 12 → 13.
9. **The two PRs:**
   - PR #230 has merged.
   - PR #229 has merged with its partition move, `RigidRelocation::Partition`. Stage 3 removes that move, and placing a refused character back on its side becomes `RelocateEntity`'s first caller.

## 1. Requirement and failures today

### 1.1 Requirement

In player and designer terms:
- A thing that goes through a doorway into the next area becomes part of that area. That covers a crate, a stalker, a thrown object, or a projectile.
- It keeps its identity, its state and what belongs to it.
- It is found where it went after either area unloads, after any number of trips, and after a save and restore.
- An ordinary monster in the next room is awake: it sees and hears the player through the doorway and fights through it, but it does not leave its room.
- A stalker follows through doors and keeps hunting even when the rooms between it and the player are not loaded.
- Replacing the whole level (new game, restore, separate levels) is unaffected.

### 1.2 Mechanics today (traced)

- **Participation:**
  - The focus zone gets all four domains.
  - Every other demanded zone gets `{Visible = NeighborVisible, Physics = NeighborPhysics}` and no Logic (`ZoneDemand.cpp:303-321`; defaults in `WorldPartitionStreamingConfig`, `ZoneDemand.h:70-83`; plumbed from `RuntimeConfig::StreamingNeighborPhysics`, `core/config/RuntimeConfig.h:57`, through `LoadedLevel.cpp:424-430`).
  - The traversal-grace record uses the same two flags (`WorldPartitionRuntime.cpp:565-571`).
  - A lingering zone gets `{}` (`WorldPartitionRuntime::Update`, linger loop).
  - Zones demanded only by radius rank at `HopCount + 1` (`ZoneDemand.cpp`, spatial seeds).
  - Fixed logic, transform propagation after physics, and post-fixed all run over `zones.Logic`; physics runs over `zones.Physics` (`EngineFramePhases.cpp:803-839`). The persistent partition is in every domain (`RuntimeWorld::BuildFrameView`).
- **Perception:**
  - Sight gathers observers and targets over the Logic partitions (`SightScan.cpp:24-40`, called with `ctx.Partitions` from `PerceptionSystem::FixedLogic`, `PerceptionSystem.cpp:156`). It traces rays through the physics world (`PhysicsQueries`), which holds whatever the Physics zones hold.
  - Hearing takes the world-wide `PerceptionStimuli::Staged` list, with no zone filter and no occlusion (`StagePerceptionStimulus`, `HearingScan.cpp:8-16`). It scans ears only in the Logic partitions (`HearingScan.cpp:35-41`) and accepts by distance.
  - `ObservationMemorySystem` also runs over the Logic partitions (`ObservationMemorySystem.cpp:168,184`).
  - So a monster in a neighbour zone is neither an observer nor an ear. It is blind and deaf, and it doesn't move.
- **Crossing:** dock crossing moves only a focus `ZoneId`. `AdvanceZoneFocus` (`DockCrossing.cpp:40-134`) has one caller (`WorldPartitionRuntime.cpp:456-485`) and crosses at most one dock per call.
- **Partitions never change on movement.** The production callers of `World::MoveEntityToPartition` (`World.h:452`) are attachments (`Attachment.cpp:171,187,236`), held records (`HeldRecords.cpp:33,116,284`) and `ProjectileSystem::KeepInZoneOf`. PR #229's `RelocateEntity` can also move a group (`Relocation.cpp`, `MoveToPartition`), and has no caller. `RuntimeWorld::MoveEntityToZone` has only test callers.
- **Followers:** `DispatchPartitionMoves` (`PartitionFollowers.cpp:25-43`) runs only in `FinalizeResidencyProcessing` (`RuntimeWorld.cpp:365`) and `CancelZoneImport`. The registered followers are attachments (`Attachment.cpp:FollowRoots`) and held records (`HeldRecords.cpp:FollowHolders`). There is none for `Parent` children.
- **Zone store:**
  - `RecordDestroyed` computes authored minus live-in-partition (`ZoneStateStore.cpp:216-244`).
  - Patches need a baseline in the capturing zone (`ZoneStateMemory.cpp:32-61`).
  - `gained` holds only `KeptWithZone` entities, and `KeepWithZone` refuses an authored id (`KeptWithZone.cpp`).
  - Import skips an authored entity only when it is authority-only or recorded destroyed (`ZonePackageImporter.cpp:648-653`). It never checks for a live holder of the id.
  - Since `9e468aad`, `ZoneStateSerialization` is installed in every game, and its `KeepsLevelState` flag alone gates patches, gained members and occupancy.
- **Navigation:**
  - Each resident zone holds its own `ZoneNavigation` (`navigation/ZoneNavigation.h`) with in-zone `NavLinkInfo` links.
  - Cross-zone queries are refused (`NavQueryPlan.cpp:128-129`, `NavigationQuery.cpp:82-83` → `NavStatus::CrossZoneUnsupported`). Agents are refused too (`NavAgentSystem.cpp:466-487`: `NoZone` for an agent in partition 0; `DestinationInOtherZone` when the target's `ZoneOf` differs).
  - A target in partition 0 (LF's pawn, `LF:src/pawn/PawnSpawn.cpp:117`) has no `ZoneOf`, so that check is skipped. Whether an off-mesh target position then fails: NV.
  - Recorded deferrals: "Cross-zone orders" (`docs/deferred.md`, under Navigation agents) and "Cross-zone reachability moves onto the cross-zone planner", which describes the dock walk (`WorldReachability.cpp`: `Walk`, `Mouth`, `Landing`) the planner should own.
- **Drop placement**, fixed since the first revision (`ce26138b`, `7c8d2ace`): `InventoryOperations::DropPartition` uses the holder's zone partition. For a holder in partition 0 it uses the holder's focus zone through `ZonePlacement::PartitionOf`, and otherwise AABB placement. Since `9d8db667` both drops and kept projectiles take their zone from one rule, `SpawnPartition` (`zone/ZonePlacement.h`), and the focus source following an entity is answered by `FocusSourceFollowing` (`app/SessionParticipantProjection.h`); §3.5 adopts it. `KeepInZoneOf` still moves a projectile's hand-gathered group after it spawns.
- **Loss Function** has no zoned world today. All of `LF:assets/levels` are scene levels, and there is no `LF:assets/worlds`. Nothing in this spec changes LF's current behaviour until it ships a world.

### 1.3 Scenarios today

The world is the fps template world `traversal3` (`kStartZone`, `kRoomTwo`, dock at about x = 8; `test/templates/SavedGamesTests.cpp:3951-3956`).

| Scenario | Today | Separated question |
|---|---|---|
| **M. Monster across a doorway** (player in B, monster in A one hop away) | A has no Logic: no sight, no hearing, no decisions, no movement. Brainless. | 2 |
| **M'. Monster reaches the doorway** (A has Logic) | Nothing stops it crossing the plane. It stays in A's partition while standing in B's space, then loses Logic or dies with A. | 4, 3 |
| **S. Stalker follows the player** | Same as M, then same as M'. Navigation refuses cross-zone targets. | 2, 3, 4, 5 |
| **A. Crate pushed through a dock** (`DISABLED_ACratePushedThroughADock...`, `SavedGamesTests.cpp:3996`) | Stays in A's partition. When A lingers its body is evicted (`PhysicsStepSystem::ZoneResidency`). It dies with A. It is rebuilt in A at B coordinates, and with no collision there it falls (NV). | 3, saves |
| **B. NPC following through a dock** (`DISABLED_AnNpcFollowingThePlayer...`, `:4075`; the NPC is moved by direct `LocalTransform` writes and kept with its zone) | Never changes partition. Dies when A unloads. | 3 (opt-in), saves |
| **F. Crate back and forth** (`DISABLED_ACratePushedBackAndForth...`, `:4325`) | As A. With a test-only move: recorded destroyed at origin; an `at_detach` crate is duplicated when its origin reloads (audit-1 W3; end to end NV). | 3, saves |
| **C. Dropped item** (`AnItemDroppedWhereThePlayerStands...`, `:4152`, enabled) | Passes since `ce26138b`. | none |
| **L. Level replacement** (`ALevelLeftAndEnteredAgain...`, `:4231`, enabled) | Passes. Must stay so. | none |

## 2. Existing mechanisms considered

| Mechanism | Has | Lacks |
|---|---|---|
| Participation flags `NeighborVisible`/`NeighborPhysics` | Per-config neighbour floor, data-driven. | No Logic flag; no notion of hop distance. |
| Participation leases (`WorldPartitionRuntime::AcquireParticipationLease`) | Game-held floors. | No production holder. The owner rejected the premise that only followers need logic. |
| `AdvanceZoneFocus` | Entity-agnostic sweep with direction bits, exact-plane departure, rectangle test, readiness check, hysteresis and safe point. | One actor; one dock per call; plane math duplicated by PR #230's `CrossAperture` (PR #230's own deferred entry "Dock focus crossings on the aperture kernel"). |
| `MoveEntityToZone` / `MoveEntityToPartition` | Identity-preserving move, journal record, body kept active to active. | No caller; no follower dispatch in a tick; leaves `Parent` children behind. |
| `PartitionFollowers` | One "shares a partition with" registry. | No `Parent` follower. |
| Zone store `gained` | Captures kept runtime entities by current partition; correct for moves. | Refuses authored ids; no residence record. |
| Track C (`zone-membership-and-hardening.md` §5) | Sweep generalisation, cost model, no auto-lease, edge cases. | Duplicates partition in `ZoneTraversalState.Current`. Swept only Logic partitions. `Persistent` puts an entity where there is no collision. Everything traverses (the opposite of the owner's rule). No persistence. No links. |
| PR #229 `RelocateEntity` (merged) | Rigid mapping, per-component rules including backend mirrors, `RelocationSerial`. | Its only caller, `LevelCarry`, is deleted, so it has none. `RigidRelocation::Partition` is a second way to change zone. `RootAndDescendants` is a full `Parent` scan. |
| Portals link crossing (`spatial-portals/02` §3, `04` §2) | Prediction-safe character crossing, body crossing by centre of mass. | Zone change via the deleted `KeepArrivedWithZone` (D12). The suite never mentions membership. D10 is anchored on the deleted `LevelCarry`. |
| `WorldReachability` dock walk (editor) | Mouth on one side and landing on the other for every dock. | Editor-only; the planner should own it (deferred entry). |

**One mechanism or two (unchanged):**
- One zone change for docks and links: the transfer, the followers, the residency record and the plane kernel.
- Two detectors. A dock joins zones in one coordinate space, so it changes no spatial state and must interpolate normally. A link maps state, straddles, and must replay under prediction (portals D14).
- A link crossing calls `RelocateEntity` (spatial), then the transfer (membership).
- Track C's dock part, the portals' link part and the five questions here are this one design. The plan docs are rewritten to point here (Stage 3 docs).

## 3. Design

### 3.1 Question 1: what is loaded

Unchanged: `ComputeZoneDemand`, residency, caps, linger, pins, leases.

### 3.2 Question 2: what thinks

- **Rule:** a demanded zone participates in Logic when its demand rank is within `NeighborLogicHops` of a focus. Rank is the minimum hop over all focus sources (`ZoneDemandRecord` merge). The focus zone is rank 0 and always thinks.
- **Exclusions:** radius-only zones (rank `HopCount + 1`), cross-graph seeds beyond the hop limit, pins without Logic, and lingering zones (`{}`) do not think. "Two hops away stays asleep" is literal with the default of 1.
- **Data, where it lives:**
  - `WorldPartitionStreamingConfig::NeighborLogicHops` (int, default 1; 0 restores today's behaviour).
  - `RuntimeConfig::StreamingNeighborLogicHops`, read as `streamingNeighborLogicHops` / `streaming_neighbor_logic_hops` beside `streamingNeighborPhysics` (`RuntimeConfig.cpp:140`).
  - Plumbed in `LoadedLevel.cpp:424-430`.
  - Overridable per graph in `GraphStreamingConfig`, beside `HopCount`, because a hub zone with many neighbours is a graph-level authoring choice.
- **Implementation:** `ZoneDemand.cpp` builds `preload` per entry from `entry.Rank.Hop` instead of one constant. The traversal-grace record (`WorldPartitionRuntime.cpp:565-571`) gets Logic too, since the zone just left is rank 1 by definition.
- **What changes for perception:** nothing in its code.
  - A thinking neighbour's monsters become observers and ears.
  - The player in partition 0 is always a sight target.
  - Rays are occluded by the walls between, because neighbour zones carry Physics by default. NV: whether cooked static collision follows Physics participation exactly.
  - Hearing stays unoccluded by distance. That is existing behaviour for the focus zone and now applies one hop out.
  - Responses and sensors in neighbour zones now fire too, as they would in the focus.
- **Cost:** all logic for the entities in rank-1 zones. Measured (memory notes, 256 Praying Men, optimised): perception about 3.3-4.5 ms per fixed tick, 81% of it rays, plus about 1.4 ms of `ObservationMemorySystem`. The cost is per thinking entity, so it scales with the population of rank-1 zones, not with zone count.
- **Gate (Stage 2):**
  - Build an LF measurement world: four zones in a line; the focus zone plus two rank-1 zones and one rank-2 zone; each populated with `bench_enemies`' population at N = 16, 32 and 64 per zone.
  - Measure `NeighborLogicHops` = 0 against 1 on the owner's iGPU (`VK_DRIVER_FILES=/usr/share/vulkan/icd.d/intel_icd.x86_64.json`, `+set window.mode borderless`, `render.profile.mode capture`), with five or more runs each.
  - Read CPU `total_frame_ms` and the fixed-logic schedule timing.
  - Pass: median frame at or under 6.94 ms at N = 32 with hops 1. The cost difference must be proportional to the rank-1 population, checked with a headless bench at the three sizes under `timeout -k`.
  - Fail: the default stays 0 and the numbers go to the owner with the perception split. Rays are the known lever.

### 3.3 Question 3: who belongs where

- **Membership is the storage partition.** No component stores a zone. `RuntimeWorld::ZoneOf` answers it.
- **Transfer:** `RuntimeWorld::MoveEntitiesToZones(span<const ZoneTransfer>)`.
  - It refuses each entry with a reason: a dead entity, a parented entity (a child's zone is its parent's), a `Held` record (its zone is its holder's), or a non-`Resident` destination.
  - It moves each root with `World::MoveEntityToPartition`, then calls `DispatchPartitionMoves` once.
  - `MoveEntityToZone` becomes its one-entry form.
  - It runs on the owner thread, outside queries. A `CommandBuffer` form waits for a game consumer that needs it from inside a query; that goes in `docs/deferred.md`.
- **What moves with an entity:**
  - Exactly what the followers move: attachments, held records, and `Parent` descendants (new).
  - The `Parent` follower builds one child map from a single `Parent` scan per dispatch round that has moves. PR #229 already folded `LevelCarry`'s own scan into `RootAndDescendants` (`world/transform/TransformHierarchy.h`); the follower and it become one function.
  - If the Stage 3 bench shows the scan is too expensive, a children index maintained by `Parent`'s hooks replaces it.
  - Scene-instance groups are not followers: an unparented member moves independently.
  - Spawns are placement, not crossings. A projectile or a dropped item gets its partition at spawn from the shared run-time spawn rule (§3.5), so `KeepInZoneOf`'s move after spawn and its hand-gathered group (`ProjectileSystem.cpp`) go away. From the next tick, the membership step owns the projectile's zone. Its launch origin seeds the crossing table.
  - Invariant, checked in tests: a child is always in its parent's partition. This closes Track C edge case 17.
- **Identity:** an authored entity keeps its authored id when it changes zone.
- **Authored held records that follow a moving holder** (reviews W7, P6). Decided: such a record leaves its zone.
  - Today `LeavesItsZone` (`HeldRecords.cpp:55-60`) treats "same partition as an authored holder" as "still in its authoring zone". That holds only while partitions never change.
  - `ParkHeldRecords` skips authored records (`HeldRecords.cpp:276`) on the assumption that the authoring package remakes them. A record carried into another zone is therefore lost there and remade at home.
  - Rule: when `FollowHolders` moves a record that carries an authored id across a zone boundary, it first applies the existing leaving path, `LeaveAuthoredSelf(..., Leaving::GroupAndIdentity)` (`HeldRecords.cpp:69-80`). The record and whatever it holds get runtime ids and leave their spawn group, exactly as `251008b9` does for an item taken by a holder in another zone.
  - From then on the record is a runtime record of its holder:
    - It is saved in the holder's zone `held` list. It is durable for an authored or kept holder (`ParkHeldRecords`, `HeldRecords.cpp:270-278`), and read by `CaptureLevelHeldRecords` through the holder's partition.
    - The origin records the authored id `destroyed` (authored minus live) and never remakes it.
    - Bringing the holder home does not restore the authored id. That matches the looted-item rule: an original and its copy never share an id.
  - Invariant this makes true: an authored held record is always in its authoring zone's partition, so `LeavesItsZone`'s partition comparison is exact. Zone moves are the only partition moves for a record, and they re-mint first.
  - Residency records (R1) keep excluding `Held`. The held-record domain owns these records, so nothing is recorded twice.
- **Kernel:**
  - `AdvanceZoneFocus` becomes `AdvanceZoneTraversal(ZoneId current, ZoneTraversalState&, const WorldPartitionIndex&, Vec3d position, options)`, with `ZoneTraversalState { Vec3d From; DockId Suppressed; }`.
  - It is built on `ApertureFrame` (PR #230), which resolves that PR's deferral, "Dock focus crossings on the aperture kernel".
  - It continues through further docks after a crossing, up to `kMaxDockCrossingsPerSweep = 4` per entity per tick. On overflow the entity stays in the last zone reached, a counter increments, and one log line is written per overload period.
  - `DockTraversalResult`, `DockTraversalStatus` and `SafeSourcePosition` keep their names, because LF reads them (`LF:src/pawn/PawnStreaming.cpp:51-54`).
  - The focus keeps calling it from `WorldPartitionRuntime::Update`.

### 3.4 Question 4: who may cross

**The rule:**

| Entity (root, in a zone partition) | Default | Authored change |
|---|---|---|
| Dynamic `RigidBody` (`Motion == Dynamic`) | crosses | none in v1 |
| In-flight projectile (`ProjectileFlight`, `EndTick == 0`) | crosses | none |
| Character (`CharacterMovement`) | stays: refused at the plane and placed back at `SafeSourcePosition` | `CrossesZones` tag: crosses |
| Anything else carrying `CrossesZones` (for example, scenario B's NPC moved by direct transform writes) | crosses | none |
| Kinematic or static bodies, and everything else | never swept, never changes zone | none |

`CrossesZones` is an authored, zero-size tag component (`SENCHA_COMPONENT("sencha.crosses_zones")`). It is the only new component.
- What existing state lacks: nothing authored says whether a character may leave its zone, and the owner's rule makes that a per-entity design choice.
- It is opt-in, on stalkers and companions only.
- It also governs link crossing for characters (portals Stage 3) and use of the navigation edge (§3.5).

The previous revision's open question about lifts and platforms is settled: kinematic bodies stay in their zone. An opt-out for dynamic props is deferred until content asks for it.

**How the membership step detects crossings without per-entity state:**
- The step owns a table rebuilt every tick: one entry `{EntityId, Vec3d position, DockId suppressed}` per current candidate, sorted by `EntityId`. It is a World resource with retained capacity.
- Each tick, for each candidate: look up its previous entry by binary search; run `AdvanceZoneTraversal` from that position to its current `WorldTransform` position, but only if the position changed; act on the result; write its entry into the new table.
- An entity with no previous entry is seeded and crosses nothing that tick. Entities that leave the candidate set drop out on the rebuild, so stale ids cannot accumulate.
- Why no component is needed:
  - Every candidate is visited every tick, so its previous position is always known. The first revision's per-entity `DockSweep` existed only because it visited changed chunks alone.
  - Presentation history is not read: `WorldTransformHistory` covers Logic partitions only and is rewritten by relocation.
- Cost: O(candidates) per tick, about 28 bytes each, plus an n log n sort. Plane tests happen only for entities that moved, against their own zone's docks.
- Seeding: a creator that knows a start point seeds it. The projectile launch origin is one; `ProjectileSystem` already includes zone headers. Stated limit: an entity created without a seed that crosses a dock in its very first moving tick is missed. That case is counted and tested.

**When it runs, and over what:**
- `FramePhase::Simulate`, per fixed tick, after `RunPostFixed` and before `CaptureWorldTransformHistory` (`EngineFramePhases.cpp:839-848`), only when a world manifest is loaded.
- On the authority only (`IsSimulationAuthority`, `world/SimulationAuthority.h:38`).
- Candidates are drawn from `zones.Physics ∪ zones.Logic` minus the persistent partition. Roots only: no `Parent`, no `Held`.
- Physics-only partitions get their `WorldTransform` at the head of the next physics step (`PhysicsStepSystem.cpp:39-41`), so they are swept one tick late. This is deterministic.
- Serial path; the order is (partition slot, chunk, row).

**Outcomes:**
- **Crossed and allowed:** queue a transfer. Transfers apply after the loop through `MoveEntitiesToZones`.
- **Crossed but not allowed** (a home-bound character), **or destination not ready** (`BlockedDestinationNotReady`): membership is unchanged, no lease is taken (invariant 5), and the entity is placed at `SafeSourcePosition`, using its character shape's capsule support when it has one.
- Placement is one engine operation beside `RelocateEntity`, sharing its backend mirror rules (body teleport, mover position). It is extracted from the two pawn clamps (`LF:src/pawn/PawnStreaming.cpp`, `templates/fps/src/PawnStreaming.cpp:58,85`); a third copy would otherwise appear here. Kept-body placement on a level change, once a third source, was deleted with level transitions.
- Placement and relocation both end by calling `RelocateFocus` for the moved entity's focus source, when it has one (§3.5). A teleport therefore re-resolves the focus.
- Whether a placement advances `RelocationSerial` is PR #229's deferred entry "Discontinuous moves without a mapping".
- Placement is the backstop. "Turns back at the threshold" is the agent's behaviour, fed by navigation (§3.5).
- Gates block physically and never change membership. One-way docks apply to entities exactly as to the focus.

### 3.5 Question 5: how they find the door

- **Where an entity is in the zone graph: the branch's one zone-layer rule** (review W3), not a second one:
  1. the entity's (or spawner's) zone partition;
  2. else the zone its streaming focus is in, answered by the focus owner;
  3. else the zone whose bounds hold the point.

  Projectile spawns and `inventory.drop` call that rule on the branch. This spec adds two consumers:
  - `NavAgentSystem` (`:466`, `:481`) uses it instead of `RuntimeWorld::ZoneOf`, so a home-bound monster ordered at the player in partition 0 correctly gets `DestinationInOtherZone`.
  - The stalker hunt uses it to read the target's zone (§3.8).

  The membership step never resolves a zone this way. It only follows docks.
- **Focus ownership** (W3, W8), decided here because rule 2 depends on it:
  - The binding from focus source to subject entity is one rule, `FocusSourceFollowing` (`app/SessionParticipantProjection.h`): the primary source follows the local control subject and a peer's source that peer's body. `PawnStreaming`, `NetZoneStreaming`, link traversal and `SpawnPartition` all read it.
- **Stale focus after a teleport** (W8): `RelocateFocus` (`WorldPartitionRuntime.cpp`) is called only by link traversal, so a teleport that crosses no dock leaves the focus, and everything that follows rule 2, in the old zone. Fixed in Stage 3:
  - Every engine discontinuous move calls `RelocateFocus` for the moved entity's bound source: the placement operation, `RelocateEntity`, and body placement on restore and on death restart.
  - A link crossing uses the zone-naming form (`SetFocus(source, ZoneId)`), because bounds are forbidden after a link (portals D1).
  - Contract, stated in `docs/zone/membership.md`: a game that teleports by writing transforms directly bypasses this and keeps a stale focus. Discontinuous moves go through the engine operation (portals invariant 2).
- **Dock edges:**
  - For each dock between two resident zones, the runtime computes its mouth on each side: the nearest navmesh point to the dock rectangle on that zone's mesh, for the agent's profile.
  - This is the `Mouth`/`Landing` logic in `WorldReachability.cpp`, moved into engine navigation so the editor's analysis asks it. That resolves the deferral "Cross-zone reachability moves onto the cross-zone planner" for docks.
  - It is computed when both zones are resident and the navigation is loaded. No cook change.
- **Plan:**
  - When an agent that may cross (`CrossesZones`) has a destination in another zone, run a breadth-first search over the dock graph from its zone to the target zone (reuse `ComputeZoneHopRanks`). The cost is hops, with an in-zone path length per hop once the planner has costs.
  - The agent's order becomes the in-zone leg to the chosen dock's mouth. The transfer, at the crossing, changes its zone and triggers a replan from the landing in the new zone.
  - A destination zone that is not resident is planned only as far as the last resident dock on the path.
  - Agents without `CrossesZones` never see dock edges. They keep `DestinationInOtherZone`, and LF's decision content turns them back.
  - This is the first slice of the roadmap's cross-zone planner (`docs/plans/engine-roadmap.md`, Navigation row, "hierarchical cross-zone planner"). It closes "Cross-zone orders" for dock graphs. Links join through the same edge type when portals Stage 6 positions them.
- **Replan on zone change:** a registered partition follower marks a moved agent's route stale (`NavAgentSystem` replan path). The route slot belongs to the old zone's mesh.

### 3.6 Saves for moved entities (Stage 5)

**One meaning of a zone record:** it says what that zone's import must do differently from its cooked scene.
- `destroyed`, `changed`: in the origin, for an entity at home.
- `moved` pointer: in the origin. It means "do not make it; zone H holds it".
- `gained`, including the new `moved` form: in the holder. It means "make it".
- `held`: in the holder's zone.
- `occupied`: in the sensor's zone.

**Data:**
- **`moved` list (origin):** `{ id, holder ZoneId, forgetting }`.
- **`moved` gained form (holder):** `{ id, origin ZoneId, parent id or none, place (world transform), record }`.
  - The record is written by `WriteEntityRecord {Authored, Saved}`, as the `whole` form is (`ZoneStateMemory.cpp:185-194`).
  - `place` is kept separate from the record so the hunt in §3.8 can move a record without rewriting its components. Import places the entity at `place`.
  - The parent edge travels as an id because `Parent` is not serialized in records (`TransformComponents.h:51-63`).

**Rules:**
- **R1. Recording a transfer:** a follower installed with the store (in the `RuntimeWorld` constructor, beside `InstallHeldRecords`) sees every `EntityPartitionMove`. For an identified, authored, non-`Held` entity X moving between two zone partitions, on the authority. Held records are excluded because they are re-minted when they cross a zone (§3.3) and then saved in their holder's `held` list.
  - Set `origin.moved[X] = to`, and erase the origin's patch and destroyed entry for X.
  - Update each holder's in-memory expected-member set.
  - If X is moving back into its origin and the origin's current residency holds X's baseline (`ResidentOf`), erase the pointer instead and reset X's capture image.
  - Moves into or out of partition 0 record nothing. Today's behaviour stands; this is a stated limit.
- **R2. Capture** (one path, `CaptureZoneState`):
  - `destroyed = authored − live − pointed`.
  - An expected member that is alive is written. One that is gone while the pointer still names this zone was destroyed here: erase the pointer and record it destroyed in the origin with its forgetting.
  - On detach, an `at_detach` member is not written and its pointer is erased.
- **R3. Import:**
  - Skip an authored package entity that is destroyed, pointed anywhere, or already alive (`PersistentEntityIndex::TryResolve`; log a warning naming the id). This fixes the duplicate.
  - Make a `moved` member only if its origin's pointer names this zone and no live entity holds the id; otherwise drop it with an error.
  - Wire `Parent` between made members by id, before `MakeHeldRecords`.
- **R4. Lifetimes:** `never` is durable, `at_restore` is session-only, `at_detach` follows R2.
- **R5. Level replacement:** `ForgetLevel`, `Clear` and `Install` drop pointers and members with everything else, so scenario L is unaffected.
- **R6. Authority only.**
- **R7. Games that do not keep level state:** pointers are always kept, as destroyed sets are. Members are written only under `KeepsLevelState`. Without it, the holder's detach erases the pointer, so the origin makes the entity fresh on its next import. That is the same "zones forget changes" meaning such a game already has.

**Store invariant (test checker):** for each authored id there is at most one of: a live entity, or a member in the zone its pointer names.

### 3.7 Client sync (Stage 6)

- **Authority side (no change):** replication restamps each chunk's zone from its partition (`ReplicationChangeStore.cpp:191-213`). The `NetEntityId` is kept, and peers that can't receive the destination are told to destroy the entity (`ReplicationSnapshot.cpp:658-704`).
- **The gap on clients:**
  - The entity's zone is not on the wire. Snapshot spawns use one fixed partition (`ReplicationSnapshot.cpp:1415-1427`).
  - A client's copy stays in its origin partition and dies when the client unloads that zone. The authority's record for it is then deferred indefinitely (`:1017-1038`).
  - A client imports zones as authored (`docs/gameplay/saves.md`), so it re-makes entities the authority moved out. It also re-makes entities the authority destroyed (NV whether anything reconciles that today).
- **Fix:**
  - Put the zone on the wire for entities whose zone differs from where they spawned.
  - The client moves a bound entity into that zone's partition if the zone is resident locally, and drops it otherwise.
  - A zone grant (`NetZoneStreaming`) carries the zone's authored ids that are absent on the authority (destroyed or pointed elsewhere), so the client's import skips them. This closes the destroyed case too.
  - Clients never sweep. Net protocol 12 → 13.

### 3.8 Stalkers in unloaded zones (Stage 7)

**Requirement:** a stalker keeps hunting while the rooms between it and the player are not loaded. It moves quickly and ignores obstacles there, and it becomes a real, physically simulated entity once it is near the player.

**Representation:** a stalker in an unloaded zone is its record, nothing else:
- An authored stalker is a `moved` pointer plus a `moved` member.
- A runtime stalker is a kept `gained` member.

**Hunt state:** a store list, `hunting`, kept in the holder's record: `{ id, next dock, seconds to arrival, target focus source }`.
- Hunt data is authored on the stalker: `ZoneHunt { float Speed }`, metres per second over dock-to-dock distances from the cooked dock endpoints.
- `ZoneHunt` is required, and it implies `CrossesZones`.

**Travel step:** runs in `FramePhase::ZoneResidency` after residency processing, on the authority, owner thread, deterministic.
- Choose the next dock along the shortest dock-graph path to the target focus zone (`ComputeZoneHopRanks`).
- Count down. On arrival, move the record to the next holder:
  - For an authored stalker, update the origin pointer (R1's write, applied to a record rather than a live entity).
  - Move the member between holder records.
  - Set `place` to the dock's landing.
- If the new holder is resident, materialise the stalker there now, using the same function R3 uses to make a member. It is then live, thinks (if rank 1), and navigates through docks (§3.5) to the player.
- If the zone loads later, R3 makes it at `place`.

**Entering a hunt:** a live stalker whose zone detaches is captured (R2) and starts a hunt if its `ZoneHunt` behaviour says so. That is a game-data decision; the engine provides the state.

**Rules:**
- A stalker with `at_detach` lifetime cannot hunt (validated at import with a warning), because its record is dropped when its zone unloads.
- Save mid-hunt: the `hunting` list is durable for `never`.

**Checks on the Stage 5 record shape (hard requirements):**
- A member can move between holder records while neither record is resident.
- A member's place can change without parsing its record.
- The pointer can be updated while the origin is not resident.

## 4. Rejected alternatives

| Alternative | Reason |
|---|---|
| Leases held by following behaviours (first revision's open question 1) | The owner rejected the premise: every monster near the player must think, not only followers. |
| Logic for every loaded zone | Hop-2 and radius-only zones would think at full cost; the owner set the limit at one hop. |
| Per-entity logic participation | Participation is per zone by construction (`BuildFrameView`); per-entity participation would be a second domain mechanism. |
| `DockSweep` on every mover (first revision) | Per-entity runtime state on every character for a rule most characters don't use. The per-tick table needs none. |
| Motion segments published by physics, movement and projectile code | Puts zone concerns into three modules. The table in the membership step sees every movement source, including direct transform writes. |
| A dock as a physics wall for home-bound characters | No per-pair or per-body collision filter exists (portals `04` §1 table: five fixed object layers). Placement is the backstop. |
| A stored "current zone" (Track C `Current`) | Duplicate canonical state. |
| `Persistent` rule (to partition 0 on detach) | No collision there. |
| Auto-leasing a zone that holds an absent entity | Violates invariant 5. |
| AABB membership on movement | Violates invariant 3. |
| Re-minting the id of an authored entity that leaves its zone | Breaks identity; `PersistableRef`s go stale. |
| One record per id across the level (audit-3 F1) | Replaces the per-zone record and save layout for no extra information. |
| Link crossing with its own migration (portals D12) | Second transfer, built on a deleted path. |
| `RelocateEntity` changing partitions | Second way to change zone; a dock crossing is not a relocation. |
| Scene-instance groups as followers | Not a spatial relation. |
| Off-world stalkers simulated in a hidden partition | Spends physics and memory on unloaded space. The requirement is "ignores obstacles until near". |
| A level-change carry | Removed; areas of one game are zones of one world. |

## 5. PR #229 and PR #230

**PR #230 (link apertures): merged.**
- It is link data, cooked frames, the kernel, validation and `ResolvedLinks`; no zone change, no `LevelCarry`.
- It took module ABI v95. The upright and unit-scale checks are one set of rules in `math/geometry/3d/RigidMapping.h` (`IsUprightMapping`, `IsRigidMapping`), folded with #229 at v96.
- Stage 3 moves dock crossing onto its kernel, resolving its deferral.

**PR #229 (relocation): merged; Stage 3 reworks it.**
- It merged with `LevelCarry` as its only caller, at module ABI v96. claude/save-correction deletes `LevelCarry` and `LevelCarryTests`, so `RelocateEntity` has no caller; its own tests (`RelocationTests`, `RelocationClassificationTests`, `TransformHistoryRelocationTests`, `PhysicsRelocationTests`) hold it.
- Stage 3 removes `RigidRelocation::Partition` and the group move `MoveToPartition` in `world/relocation/Relocation.cpp`, both still on `main`.
- Share `RootAndDescendants` with the `Parent` follower.
- Add the placement operation of §3.4. Refusing a home-bound character at a dock is its first production caller; link traversal (portals Stage 3) is next.

## 6. Staged execution

- Each stage is buildable and revertible, verified with targeted headless filters.
- Stages 3, 4 and 5 develop in order but merge as one unit: membership without Stage 5 would record a moved authored entity as destroyed on save.
- Sizes are rough source/test lines and should be treated as floors. The last epic ran about four times its estimate.

| Stage | Delivers | Gates | Main files | Size | ABI / format |
|---|---|---|---|---|---|
| **1. Failing scenarios** | New template scenario tests in the `traversal3` world. The monster is built in code from engine components (`SightSensor`, `HearingSensor`, `CharacterMovement`, an ability, a `NavAgentRequest` toward the player; the fps template has no monster content). M: the monster in A, with the player in B, observes the player through the doorway (`PerceptionFrame`), its attack reaches the player, it never enters B's partition or crosses the plane, and its order to the player ends `DestinationInOtherZone`. S: a stalker (`CrossesZones`) follows through, belongs to B, survives A unloading, is not duplicated, and keeps a counter value. Save and restore after M and S. Scenario B gains `CrossesZones` on its NPC. All stay `DISABLED_` until their stage passes. | They compile and fail for the intended reason when enabled locally. A `docs/deferred.md` entry names every disabled scenario (A, B, F, M, S), the mechanisms each needs (Logic behind the player, membership, residency record, dock navigation), and the trigger (W5; CLAUDE.md "No silent deferral"). It also enters `runtime-stable-identity.md` §4's residency deferral, which was never entered. | `test/templates/SavedGamesTests.cpp`, `docs/deferred.md` | 0 / 600 | none |
| **2. Neighbour zones think** | `NeighborLogicHops` (config, graph override, runtime config key), rank-based participation, grace with Logic; LF measurement world and bench. | `ZoneDemandTests`: rank 1 thinks, rank 2 / radius-only / linger do not, 0 restores today. M's perception and attack halves pass. §3.2 iGPU measurement recorded under `docs/plans/evidence/`. | `zone/ZoneDemand.h/.cpp`, `WorldPartitionRuntime.cpp`, `core/config/RuntimeConfig.h/.cpp`, `app/LoadedLevel.cpp`, `GraphStreamingConfig`; LF world generator | 80 / 200, plus about 250 LF tooling | module-facing struct: ABI bump; config key additive |
| **3. Membership and crossing rule** | Kernel (`AdvanceZoneTraversal` on `ApertureFrame`, continuation, cap); `MoveEntitiesToZones`; `Parent` follower; membership step and table; `CrossesZones`; #229's partition move removed, placement added; `KeepInZoneOf` via the spawn rule; plan docs rewritten (Track C §5, portals D10/D12, `02` §2.2 and §3.8, `04` §2.5, `06` §9, `runtime-stable-identity.md` §4, `11` §5); `docs/zone/membership.md`. | In-session halves only, asserted in a runtime test because the template tests stay disabled until Stage 5: A and F's crate is in the right zone and is one live entity; B's NPC (tagged) changes zone; M's threshold half; S's follow half. The restore halves of A and F cannot pass here. They need the residency record and are Stage 5 gates (W5). Focus re-resolves after a placement or relocation that crosses no dock (W8); an authored held record carried across a zone by its holder gets a runtime id and its origin records it destroyed (W7). Existing `DockCrossingTests` unchanged; two docks in one tick; AABB overlap with no change; one-way dock and closed gate; home-bound placed at the plane; destination not ready → placed, then crosses on the tick it gains Physics; child-in-parent's-partition checker; static population gets zero plane tests; plane tests scale with movers. Bench: moving population in `scripts/bench_streaming.sh`. | `zone/DockCrossing.*`, new `zone/ZoneMembership.*`, `world/RuntimeWorld.*`, `ecs/PartitionFollowers`, transform module, `app/EngineFramePhases.cpp`, `world/relocation/*`, `zone/WorldPartitionRuntime.*` (`RelocateFocus` callers), `world/held/HeldRecords.cpp` (`FollowHolders`), `templates/fps/src/PawnStreaming.cpp`, `projectile/ProjectileSystem.cpp`, `world/ComponentManifest.h` | 550 / 800 (plus the #229 rework) | new authored component: ABI bump; scene format 3 unchanged (component additive) |
| **4. Navigation through docks** | `NavAgentSystem` on the shared zone rule; dock mouths in engine navigation (editor reachability asks it); dock-graph leg planning for `CrossesZones` agents; replan follower. | S follows by its own navigation (the test drops its scripted motion). **B done for real** (W5, W6): the NPC gets a `NavAgent`, a mover and `CrossesZones` instead of positions written by the test, and follows the player through the dock. This needs Stage 2's Logic behind the player; with `NeighborLogicHops = 0` it must fail. M's monster stops with `DestinationInOtherZone`; a home-bound agent never routes through a dock; `WorldReachability` tests unchanged. | `navigation/NavAgentSystem.cpp`, new `navigation/DockNavigation.*`, `editor/.../WorldReachability.cpp` | 600 / 600 | ABI if public nav headers change; no cook change |
| **5. Saves for moved entities** | §3.6 R1-R7: `moved` list, `moved` member with `place`, transfer follower, capture and import rules, live-id refusal. | **Enable** `DISABLED_ACratePushedThroughADock...`, `DISABLED_AnNpcFollowingThePlayer...`, `DISABLED_ACratePushedBackAndForth...` and the S and M save/restore tests. The restore halves of A and F pass only now, and they are this stage's acceptance (W5). `never`/`at_restore`/`at_detach` matrix; duplicate-on-origin-reload regression (fails first), including A walking back into the start zone in-session while the moved crate lives (W6); an authored holder's records keep their ids; with and without `KeepsLevelState`; L unchanged; old save fixture loads, new fixture with `moved`. | `zone/ZoneStateStore.*`, `ZoneStateMemory.*`, `ZoneStateLists.*`, `ZonePackageImporter.cpp`, `world/RuntimeWorld.cpp`, `docs/gameplay/saves.md`, `test/fixtures/saves/` | 500 / 800 | save container 2 unchanged; `moved` list and form additive |
| **6. Client sync** | §3.7. | Two-machine harness: a moved crate is in the right partition on the client, survives the client unloading its origin, and is not re-made; a destroyed authored entity is not re-made. | `net/ReplicationSnapshot.cpp`, `ReplicationChangeStore.cpp`, `NetZoneStreaming.cpp`, protocol docs | 350 / 400 | net protocol 12 → 13 |
| **7. Stalkers in unloaded zones** | §3.8: `ZoneHunt`, `hunting` list, travel step, materialisation. | A stalker left behind two zones away arrives at the player's neighbour zone after the expected travel time, live, then navigates in; save mid-hunt and restore resume it; an `at_detach` hunter warns; no duplicate when the zone it passes through loads mid-hop. | `zone/ZoneHunt.*` (new), `ZoneStateStore.*`, `ZonePackageImporter.cpp` | 450 / 600 | new authored component: ABI bump; `hunting` list additive |

**Totals:** about 2,530 source and 4,000 test lines, plus LF tooling; PR #229's 2,750 have merged.

Each stage records its deferrals in `docs/deferred.md`:
- an opt-out for dynamic props;
- moves through the persistent partition;
- the `CommandBuffer` transfer;
- a children index;
- links on the navigation edge.

Stage 5 resolves `runtime-stable-identity.md` §4's "cross-zone residency transfer"; Stage 4 resolves "Cross-zone orders" for docks.

## 7. Open questions for the owner

None blocks the plan. One conditional decision:
- If Stage 2's measurement misses the 6.94 ms frame at 32 enemies per neighbour zone, choose between:
  - (a) a slower sight-scan interval for non-focus zones (the existing `ScanIntervalTicks` mechanism, made per participation rank);
  - (b) shipping with `NeighborLogicHops = 0` as the default until perception's ray cost is cut;
  - (c) a lower population target for LF's zones.

  The numbers will come with the request.
