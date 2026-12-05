# zone

Snapshot `97ed48e4` (2026-10-30). Layer: world and frame.

## 1. Frame phases

- `ZoneResidency`: the phase at `engine/src/app/EngineFramePhases.cpp:727` updates zone streaming and then `WorldPartitionRuntime` (`engine/src/app/EngineFramePhases.cpp:732`).
- `DrainAsyncTasks`: `AsyncZoneLoader` (`engine/include/zone/AsyncZoneLoader.h:39`) builds zones on `AsyncTaskQueue` (`engine/include/zone/AsyncZoneLoader.h:47`), whose results commit in `DrainAsyncTasks` (`engine/src/app/EngineFramePhases.cpp:713`).

## 2. Inputs

- The cooked world manifest, read by `ReadWorldPartitionManifest` (`engine/src/zone/WorldPartitionManifest.cpp:294`).
- Focus, pins and neighbour policy per update, turned into demand by `ComputeZoneDemand` (`engine/include/zone/ZoneDemand.h:183`).
- Zone content packages, imported by `ImportZonePackageHidden` (`engine/include/zone/ZonePackageImporter.h:61`).
- Module dependencies: assets, core, ecs, jobs, math, runtime, world.

## 3. Outputs

- Zone residency and participation, `ZoneParticipation` (`engine/include/zone/ZoneParticipation.h:3`): consumed by `RuntimeWorld` to build each frame's partition view.
- Demand records, `ZoneDemandRecord` (`engine/include/zone/ZoneDemand.h:44`): read by app and the level editor (`editor/level_editor/src/workspace/PartitionOutline.cpp`).
- Adjacency, `WorldPartitionIndex` (`engine/include/zone/WorldPartitionIndex.h:13`), and dock crossings, `DockTraversalResult` (`engine/include/zone/DockCrossing.h:24`): consumed within zone by demand and streaming.
- Remembered zone state, `ZoneStateStore` (`engine/include/zone/ZoneStateStore.h:33`): replayed when a zone streams back in.

## 4. Central decisions

- `WorldPartitionRuntime::Update` (`engine/src/zone/WorldPartitionRuntime.cpp:426`): decides which zones load, attach, change participation, detach and unload this frame.
- `ComputeZoneDemand` (`engine/include/zone/ZoneDemand.h:183`): ranks zones by focus, pins, hops and cost, and applies the cap.
- `ValidateWorldPartitionManifest` (`engine/src/zone/WorldPartitionValidation.cpp:87`): accepts or refuses a manifest's ids, endpoints and pairings.
- `ImportZonePackageHidden` (`engine/include/zone/ZonePackageImporter.h:61`): builds a zone into a hidden partition so publication can be atomic.

## 5. Invariants

- A zone within `NeighborLogicHops` (default 1) of a focus thinks; farther, radius-only and lingering zones do not: `ZoneDemand.NeighborsPreloadVisibleAndOnlyTheNearestThinkByDefault`, `ZoneDemand.AZoneDemandedOnlyByRadiusDoesNotThink` (`test/runtime/ZoneDemandTests.cpp`), `WorldPartitionRuntimeTest.TheZoneJustLeftThinksThroughItsGraceAndSleepsWhileItLingers` (`test/runtime/WorldPartitionRuntimeTests.cpp`).
- A character moves itself only in a zone that thinks; in a zone with Physics and no Logic it holds still, since nothing composes its motion there: `NavAgentWalk.AZoneThatKeepsPhysicsButStopsThinkingHoldsItsWalkingAgentsStill` (`test/navigation/NavAgentWalkTests.cpp`).
- An agent with `CrossesZones` follows an entity through docks, and one without it is told `DestinationInOtherZone` (`docs/navigation/runtime.md`, "Through docks"): `DockNavigation.*` (`test/navigation/DockNavigationTests.cpp`), the follower and monster scenarios in `test/templates/SavedGamesTests.cpp`.
- The cap evicts by hop, then derived cost, then id: `ZoneDemand.CapEvictsByHopThenDerivedCostThenId` (`test/runtime/ZoneDemandTests.cpp`).
- A failed finalize cancels without publication: `AsyncZoneLoad.FailedFinalizeCancelsWithoutPublication` (`test/runtime/AsyncZoneLoadTests.cpp`).
- A destroyed entity stays destroyed across a restream: `ZoneStateMemory.DestroyedEntityStaysDestroyedAcrossRestream` (`test/runtime/ZoneStateStoreTests.cpp`).
- A self-loop in the manifest is reported: `WorldPartitionValidation.SelfLoopFires` (`test/runtime/WorldPartitionValidationTests.cpp`).
- A swept dock crossing survives fast movement: `DockCrossing.SweptCrossingHandlesFastMovement` (`test/runtime/DockCrossingTests.cpp`).
- An entity that goes through a dock belongs to the zone it entered, a character without `CrossesZones` is put back at the plane, and a child stays in its parent's partition (`docs/zone/membership.md`): `ZoneMembership.*` (`test/runtime/ZoneMembershipTests.cpp`).
- A hunter left behind keeps hunting as its record while its zone is away, goes on live through a loaded zone that does not think, arrives in the zone that does knowing whom it hunts and sent after it, finds its quarry by identity or ends its hunt when that one is gone, arrives live in the loaded zone it reaches after its travel time, resumes from a save, is made once when its own zone loads mid-hunt, and warns when its lifetime is `at_detach` (`docs/zone/hunting.md`): `SavedGames.AStalker*` (`test/templates/SavedGamesTests.cpp`), the hunting cases in `test/runtime/ZoneMovedEntityTests.cpp`, `ZoneClientSyncTest.AHunterTravellingFromAnUnloadedZoneIsSeenArrivingByTheClientAndThenReplicates` (`test/runtime/ZoneClientSyncTests.cpp`), `ZoneHuntTravelTest.*` (`test/runtime/ZoneHuntTravelTests.cpp`).

### Unchecked

- None identified in this pass.

## 6. Size

- 5,700 lines in 28 files.
- CCN 105 `ValidateWorldPartitionManifest` (`engine/src/zone/WorldPartitionValidation.cpp:87`); CCN 85 `ReadWorldPartitionManifest` (`engine/src/zone/WorldPartitionManifest.cpp:294`); CCN 78 `WorldPartitionRuntime::Update` (`engine/src/zone/WorldPartitionRuntime.cpp:426`).

## 7. Docs that contradict the code

- `docs/core-systems-map.md:42` lists a `ZoneRuntime` header under zones; no such file or symbol exists in the tree.
- `docs/core-systems-map.md:21` describes zone streaming through `ZoneLoadPackage`; no such type exists in the tree.
