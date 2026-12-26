# anatomy

Snapshot `1c07c5170` (2026-12-24). Layer: gameplay simulation, above anim and physics, which know neither it nor each other.

## 1. Frame phases

- `Simulate`, all in `PosedHitBodySystem` (`engine/include/anatomy/PosedHitBodySystem.h`): the FixedLogic lane decides who has parts, before rigs are composed; the Physics lane settles capsules after movers are made; the PostFixed lane places the parts after `AnimPoseSystem`.
- `ZoneResidency`: parts go with a zone that leaves physics.
- `Engine::Run` (`engine/src/app/Engine.cpp`) is the call site, on every host with physics.

## 2. Inputs

- The anatomy asset, `AnatomyData` (`engine/include/anatomy/AnatomyData.h`, `docs/gameplay/anatomy.md`), through the rig that names it, `AnimBoundRig::Anatomy` (`engine/include/anim/AnimRigBinding.h`).
- The simulated pose of each character, `AnimPosePool` (`engine/include/anim/AnimPosePool.h`).
- Its capsule, `CharacterMoverPool::BodyOf` (`engine/include/physics/CharacterMoverPool.h`).
- Module dependencies: anim, app, assets, core, ecs, gameplay_tags, math, physics, world.

## 3. Outputs

- One body of parts for each posed rig, through `PhysicsWorld::AddBodyOfParts` and `PlaceBodyOfParts`: consumed by every query that asks as a shot.
- Whether the capsule meets Shot, through `PhysicsWorld::SetCollisionFilter`.
- `PosedHitBody` (`engine/include/anatomy/PosedHitBody.h`), neither saved nor replicated, and the `AnimSimulatedPoseConsumer` it brings.
- `AnatomyBindings` (`engine/include/anatomy/AnatomyBinding.h`), a World resource the host publishes: names turned into joints.
- `CharacterPartsBodies` (`engine/include/anatomy/CharacterPartsBodies.h`), a World resource: how many bodies of parts each character has, and the capsule shots pass for them. `PosedHitBody` holds the body itself.

## 4. Central decisions

- `FaultsOf` (`engine/src/anatomy/AnatomyData.cpp`): what is wrong with an anatomy. `Compile` beside it refuses an authored one for the first of them, and the editor's Body lens shows them all.
- `PosedHitBodySystem::Update` (`engine/src/anatomy/PosedHitBodySystem.cpp`): makes, places or takes away one character's parts.
- `CharacterPartsBodies::Settle` (`engine/src/anatomy/CharacterPartsBodies.cpp`): whether shots strike a character's capsule or its parts, however many rigs it has.
- `PlaceAnatomyShapes` (`engine/src/anatomy/PosedAnatomyShapes.cpp`): where the shapes are for a pose and a scale.

## 5. Invariants

- A head outside the capsule is struck where the pose has it: `PosedHitBody.AHeadALungeCarriesOutOfTheCapsuleIsStruckWhereItIs` (`test/runtime/PosedHitBodyTests.cpp`).
- One of the capsule and the parts is struck, whatever changes: `PosedHitBody.OneOfTheCapsuleAndThePartsIsStruckWhileTheRigLoadsAndEverAfter` and `PosedHitBody.AMoverMadeAgainIsNoGap` (`test/runtime/PosedHitBodyTests.cpp`).
- A capsule gives way until the last of a character's rigs has gone: `PosedHitBody.ACapsuleGivesWayUntilTheLastOfTwoRigsUnderItHasGone` (`test/runtime/PosedHitBodyTests.cpp`).
- An anatomy binds to no skeleton but its own: `PosedHitBody.AnAnatomyForAnotherSkeletonIsSaidAndLeavesTheCapsuleStruck` (`test/runtime/PosedHitBodyTests.cpp`).
- A fault in an anatomy does not stop a rig: `OptionalDependency.ARigLoadsWithoutAnAnatomyThatDoesNotAndHasItOnceItIsMended` (`test/runtime/OptionalDependencyTests.cpp`).
- No body outlives its character, anatomy or zone: `PosedHitBody.NothingIsLeftWhenTheCharacterItsAnatomyOrItsZoneGoes` (`test/runtime/PosedHitBodyTests.cpp`).
- Workers and a window change nothing: `PosedHitBody.TheSamePartsAreInTheSamePlacesWithOrWithoutAWindowForAnyWorkerCount` (`test/runtime/PosedHitBodyTests.cpp`).
- A fault names the part: `AnatomyData.AFaultNamesThePart` (`test/runtime/AnatomyDataTests.cpp`).
- Everything wrong is said of its part, and only a body with nothing wrong loads: `AnatomyData.EverythingWrongIsSaidOfItsPartAndABodyWithNothingWrongIsTheOneThatLoads` (`test/runtime/AnatomyDataTests.cpp`).
- What no schema has checked is read without a fault: `AnatomyData.WhatNoSchemaHasCheckedReadsAsWhatItSaysAndNothingForTheRest` (`test/runtime/AnatomyDataTests.cpp`).
- What the editor writes is what this loads, or its card says why not, after every act: `AnatomySoundnessTest` (`test/editor/AnatomySoundnessTests.cpp`). The format is read here and written in `editor/animation_editor/src/authoring/AnatomyWriting.cpp`, so a change to it touches both.
- anim and physics do not include each other or this: rule N of `scripts/check_engine_layering.sh`.

### Unchecked

- Nothing in a game reads the file's joints and mass yet (`docs/plans/anatomy.md`, B8). The editor's Body lens draws and edits them, and tests cover how they load.

## 6. Size

- 1,232 lines in 13 files.
- CCN 12 `AnatomyBindings::Resolve` (`engine/src/anatomy/AnatomyBinding.cpp`); CCN 11 `PosedHitBodySystem::PosedAnatomyOf` (`engine/src/anatomy/PosedHitBodySystem.cpp`); CCN 10 `PosedHitBodySystem::Update` (`engine/src/anatomy/PosedHitBodySystem.cpp`).

## 7. Docs that contradict the code

- None found.
