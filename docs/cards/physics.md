# physics

Snapshot `97ed48e4` (2026-10-30). Layer: motion and space.

## 1. Frame phases

- `Simulate` (Physics lane): `RunPhysics` (`engine/src/app/EngineFramePhases.cpp:804`) runs `PhysicsStepSystem::Physics` (`engine/include/physics/PhysicsStepSystem.h:21`), `CharacterControllerSystem::Physics` (`engine/include/physics/CharacterControllerSystem.h:17`) and `SensorOverlapSystem::Physics` (`engine/include/physics/SensorOverlapSystem.h:11`).
- `BodyCarrySystem::Physics` (`engine/include/carry/BodyCarrySystem.h`) runs before the physics step and gives each carried body its target (`docs/gameplay/carrying.md`).
- `ZoneResidency`: `PhysicsStepSystem::ZoneResidency` (`engine/include/physics/PhysicsStepSystem.h:20`) evicts and restores bodies as zones change.
- `RegisterPhysics` (`templates/fps/src/FpsGame.cpp:88`) is called by each game template; the engine does not schedule physics itself.

## 2. Inputs

- Bodies, `RigidBody` (`engine/include/physics/components/RigidBody.h:8`, `docs/physics/rigid-bodies.md`), and collision shapes, `CollisionShape` (`engine/include/physics/CollisionShape.h:30`).
- Joints, `PhysicsJoint` (`engine/include/physics/components/PhysicsJoint.h`, `docs/physics/rigid-bodies.md`, "Authored joints").
- Vehicles, `Vehicle` and the `VehicleControls` that drive it (`engine/include/physics/components/Vehicle.h`, `docs/physics/vehicles.md`), and the definition it names, `VehicleDefinition` (`engine/include/physics/VehicleDefinition.h`).
- Character moves, driven through `CharacterMoverPool` (`engine/include/physics/CharacterMoverPool.h:23`) by movement's character step (`engine/src/movement/CharacterTickStep.cpp`).
- Bodies made of parts, `BodyOfPartsDesc` (`engine/include/physics/BodyParts.h`, `docs/physics/rigid-bodies.md`, "A body made of parts"): made by anatomy's `PosedHitBodySystem` (`docs/cards/anatomy.md`).
- Zone collision geometry, `AttachZoneCollision` (`engine/include/physics/ZoneCollision.h`).
- Module dependencies: app, authored, core, ecs, math, movement, time, world.

## 3. Outputs

- Simulated transforms written back by `RigidBodyBinding` (`engine/include/physics/RigidBodyBinding.h:31`): consumed by transform propagation and render.
- `CharacterMoveResult` (`engine/include/physics/CharacterMover.h:84`): support and collision results, returned to the mover pool by `Move` (`engine/src/physics/CharacterMoverPool.cpp:237`).
- `PhysicsQueries` (`engine/include/physics/PhysicsQueries.h:49`): rays and sweeps, consumed by projectile, perception, spatial and logic.
- `HitRegionResolver::RegionStruck` (`engine/include/physics/HitRegionResolver.h`): which part of an entity a strike landed on, consumed by projectile and a game's guns.
- `CollectBodyPrimitives` (`engine/include/physics/BodyPrimitives.h`): the primitives of the bodies in a box, consumed by `physics.debug.draw`.
- `RaycastThroughLinks`, `SweepShapeThroughLinks` (`engine/include/physics/LinkedPhysicsQueries.h`): the same continued through one world link, meeting the local collision sets at its apertures, consumed by `physics.trace` and projectiles (`docs/zone/links.md`, "Queries through a link").
- `HeldPointFromOwner`, `RayStartFromOwner`, `RaycastFromOwner` (`engine/include/zone/OwnedRay.h`): which side of a link a point somebody holds is on, and so what they fire or aim from it, consumed by projectiles, contact lines, the authored queries, `interact.use` and carrying (`docs/zone/links.md`, "Which side a shot starts on"). `PlaceFromOwnerAt` beside them answers it for what somebody puts into the world, consumed by `inventory.drop` and `scene.spawn`.
- The bodies a reporting body touches, `ContactEvent` (`engine/include/physics/PhysicsContacts.h`): no consumer yet (`docs/deferred.md`, "Authored contact reporting").
- The joints a step broke, `BrokenConstraint` (`engine/include/physics/PhysicsConstraintTypes.h`): consumed by `JointBinding`, whose `Broken` (`engine/include/physics/JointBinding.h`) `JointBreakSystem` (`engine/include/app/JointBreakSystem.h`) delivers to responses as `joint.broken`.
- Sensor enter, stay and exit, `SensorOccurrence` (`engine/include/physics/SensorOverlaps.h:26`): consumed by logic responses.

## 4. Central decisions

- `RigidBodyBinding::SyncToPhysics` (`engine/src/physics/RigidBodyBinding.cpp:250`): pushes changed authored transforms and shapes into the simulation.
- `RigidBodyBinding::Reconcile` (`engine/src/physics/RigidBodyBinding.cpp:160`): creates and removes bodies when components or residency change.
- `SensorOverlaps::Commit` (`engine/src/physics/SensorOverlaps.cpp:40`): turns this tick's overlap sample into enter, stay and exit occurrences.
- `BodyContactListener::EndStep` (`engine/src/physics/BodyContactListener.cpp:251`): turns the contacts a step found into one began, persisted or ended event per pair.
- `PhysicsWorld::GroupBodies` (`engine/src/physics/PhysicsGroups.cpp`): which bodies go as one at openings, on a relocation and in fluid (`docs/physics/rigid-bodies.md`, "Body groups").
- `BodyPairFilter::CanCollide` (`engine/src/physics/BodyPairFilters.cpp:15`): tells the step which pairs of bodies meet by channel (`docs/physics/collision-channels.md`), which pass through each other and which local collision set a body meets, before it looks for contacts.
- `PhysicsWorld::SetCollisionFilter` (`engine/src/physics/PhysicsWorld.cpp`): the one way what a living body meets changes, a character's movement included.
- `PhysicsWorld::PlaceBodyOfParts` (`engine/src/physics/BodyParts.cpp`): poses a body made of parts for queries, and wakes nothing.
- `StruckLevel` (`engine/src/physics/LevelGeometry.cpp`): whether what a query struck is the level, asked of the hit.
- `AddJoint` (`engine/src/physics/PhysicsJoints.cpp`): the one way every kind of joint is checked, made and held (`docs/physics/rigid-bodies.md`, "Joints").
- `FaultOf` (`engine/src/physics/JointFaults.cpp`): what makes a joint's description one of no joint, asked by the facade, the binding and Kyusu.
- `ApplyVehicleControls` (`engine/src/physics/PhysicsVehicles.cpp`): the one way a vehicle is driven; `PedalsFor` (`engine/src/physics/DrivenVehicle.cpp`) decides whether throttle drives or brakes.
- `WheelCast::Collide` (`engine/src/physics/DrivenVehicle.cpp`): has a wheel meet what its chassis meets, by the step's own rules.
- `JointBinding::SyncToPhysics` (`engine/src/physics/JointBinding.cpp`): makes a backend joint of each component whose ends are here, after the bodies.
- `VehicleBinding::SyncToPhysics` (`engine/src/physics/VehicleBinding.cpp`): makes a backend vehicle of each component whose body is here, before the joints.
- `FluidBuoyancy::Apply` (`engine/src/physics/FluidBuoyancy.cpp`): which fluid acts on which body, and what wakes when a fluid volume changes (`docs/physics/fluid-volumes.md`).
- `FluidSolidColliders::Sync` (`engine/src/physics/FluidSolidColliders.cpp`): the slab each solid tile of a fluid's surface collides as (`docs/physics/fluid-volumes.md`, "Solid patches").
- `PoseDriver::Aim` (`engine/src/physics/PoseDriver.cpp`): what a driven pose's motors are told each collision step (`docs/physics/rigid-bodies.md`, "Driven poses").
- `JointBreaker::EndStep` (`engine/src/physics/JointBreaker.cpp`): finds the joints that carried more than their limit in a step.
- `SwingLimit` (`engine/include/math/geometry/3d/SwingTwist.h`): how far a swing and twist joint's oval cone lets its axis lean each way, for what draws, fits or judges one.

## 5. Invariants

- Sensor occurrences are sorted independent of observation order and generationally safe: `SensorOverlaps.SortedIndependentOfObservationOrderAndGenerationallySafe` (`test/physics/SensorOverlapTests.cpp`).
- Overflow rejects the whole sample without false exits: `SensorOverlaps.OverflowRejectsWholeSampleWithoutFalseExits` (`test/physics/SensorOverlapTests.cpp`).
- A fast character crossing is observed: `SensorPhysics.FastCharacterCrossingIsObserved` (`test/physics/SensorOverlapTests.cpp`).
- Reconcile restores evicted bodies faithfully: `PhysicsResidency.ReconcileRestoresEvictedBodiesFaithfully` (`test/physics/PhysicsResidencyTests.cpp`).
- Evict and restore cycles are stable: `PhysicsResidency.EvictRestoreCyclesAreStable` (`test/physics/PhysicsResidencyTests.cpp`).
- Reconcile skips when nothing structural changed: `RigidBodyBinding.ReconcileSkipsWhenNothingStructuralChanged` (`test/physics/RigidBodyBindingTests.cpp`).
- Contact events do not depend on the order bodies were made in: `BodyContactEvents.TheirOrderDoesNotDependOnTheOrderBodiesWereMadeIn` (`test/physics/BodyContactEventTests.cpp`).
- A removed body is of no group any more: `BodyGroup.ABodyThatIsRemovedIsOfNoGroupAnyMore` (`test/physics/BodyGroupTests.cpp`).
- An excluded pair parts at once, asleep or not: `ExclusionAtRest.ExcludingAPairLetsItFallThroughInTheNextStep` (`test/physics/BodyPairExclusionTests.cpp`).
- A body that reuses a removed one's id inherits no exclusion: `BodyPairExclusion.ALaterBodyWithTheSameIdInheritsNoPair` (`test/physics/BodyPairExclusionTests.cpp`).
- What sleeps beside a body made of parts sleeps on while it moves: `BodyOfParts.WhatSleepsBesideItSleepsOn` (`test/physics/BodyOfPartsTests.cpp`).
- A body back on its default channels costs its pairs nothing: `CollisionFilterChange.BackToItsDefaultItCostsThePairsNothingAgain` (`test/physics/CollisionFilterChangeTests.cpp`).
- A change of the static geometry a body meets acts in the next step, asleep or not: `StaticCollisionAtRest.AChangeActsInTheNextStep` (`test/physics/BodyStaticCollisionTests.cpp`).
- Removing one joint does not change how the rest are solved: `EveryJoint.AnothersRemovalDoesNotChangeHowTheRestAreSolved` (`test/physics/JointRuleTests.cpp`).
- A joint at rest does not break on the load of an earlier step: `EveryJoint.ASleepingLoadedJointDoesNotBreak` (`test/physics/JointRuleTests.cpp`).
- What hangs from a joint that grips comes to rest and sleeps: `Joints/GrippingJoint.WhatItHoldsComesToRestAndSleepsWhereItMovesOnWithoutFriction` (`test/physics/JointFrictionTests.cpp`).
- A cone leans as far each way as `SwingLimit` says: `SwingTwistConstraint.LeansWithinTheOvalSwingLimitDescribes` (`test/physics/JointTests.cpp`).
- A joint waits for an end that is named and not here: `AuthoredJoint.AnEndThatIsNotHereIsWaitedForAndIsNeverTheWorld` (`test/physics/AuthoredJointTests.cpp`).
- A joint's angle means the same after its zone leaves and returns, and after a load: `AuthoredJoint.AHalfOpenDoorReadsTheSameAngleWhenItsZoneReturns` (`test/physics/AuthoredJointTests.cpp`) and `AuthoredJointSave.AHalfOpenDoorIsStillHalfOpenAfterALoad` (`test/physics/AuthoredJointSaveTests.cpp`).
- Two joints on one pair keep it apart until both are gone: `AuthoredJoint.TwoJointsOnOnePairKeepItApartUntilBothAreGone` (`test/physics/AuthoredJointTests.cpp`).
- What a driven pose is made of is in no query, contact, sensor or count: `PoseDrive.WhatItIsMadeOfIsNowhereToBeFound` (`test/physics/PoseDriveTests.cpp`).
- A carry leaves no constraint behind however it ends: `EachWay/CarryEnds.CleanlyAndCanBeginAgain` (`test/physics/CarryTests.cpp`).
- The default profiles meet wherever the object layers pair, which lets two bodies without a pair filter skip the channel rule: `static_assert` on `DefaultsMeetWhereLayersPair` (`engine/src/physics/PhysicsLayers.h`) and `CollisionChannelTable.DefaultProfilesMeetWhereverTheOldLayerTablePairs` (`test/physics/CollisionChannelTableTests.cpp`).
- Wheels pass through what the chassis is excluded from: `VehicleWheels.PassThroughABodyTheChassisIsExcludedFrom` (`test/physics/VehicleWheelTests.cpp`).
- Two worlds given a vehicle's state, body and controls stay bit for bit together: `VehicleStateOn.TwoWorldsDrivenAlikeFromItStayTogether` (`test/physics/VehicleStateTests.cpp`).
- A vehicle loaded from a save mid-drive goes on bit for bit as the one saved: `AuthoredVehicleOf.ASaveMidDriveDrivesOnToTheLastBit` (`test/physics/AuthoredVehicleTests.cpp`).
- The body step's trace matches one committed hash on every platform: `PhysicsWorld.TraceHashIsStable` (`test/physics/PhysicsWorldTests.cpp`), with joints `JointTrace.HashIsStable` (`test/physics/JointTests.cpp`), and with vehicles `VehicleTrace.HashIsStable` (`test/physics/VehicleTests.cpp`) and `TrackedVehicleTrace.HashIsStable` (`test/physics/TrackedVehicleTests.cpp`).

### Unchecked

- None identified in this pass.

## 6. Size

- 6,947 lines in 64 files of `engine/include/physics` and `engine/src/physics`, counted 2026-12-16.
- CCN 17 `RigidBodyBinding::SyncToPhysics` (`engine/src/physics/RigidBodyBinding.cpp:250`); CCN 16 `RigidBodyBinding::Reconcile` (`engine/src/physics/RigidBodyBinding.cpp:160`); CCN 14 `SensorOverlaps::Commit` (`engine/src/physics/SensorOverlaps.cpp:40`).

## 7. Docs that contradict the code

- None found.
