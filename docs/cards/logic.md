# logic

Snapshot `97ed48e4` (2026-10-30). Layer: gameplay simulation.

## 1. Frame phases

- `Simulate` (FixedLogic lane): `ResponsesSystem::FixedLogic` (`engine/include/logic/ResponsesSystem.h:129`) runs queued responses each tick.
- `ZoneResidency`: `ResponsesSystem::ZoneResidency` (`engine/include/logic/ResponsesSystem.h:130`) keeps and restores response state as zones change.
- `RegisterResponsesSystem` (`engine/src/app/Engine.cpp`) is the engine's call site.

## 2. Inputs

- Entities' authored responses, `Responses` (`engine/include/logic/Responses.h:24`), and their sets, `ResponseSetStore` (`engine/include/logic/ResponseSet.h:67`).
- Trigger-volume overlaps and interaction requests, `SensorInteractions` (`engine/include/logic/SensorEventSystem.h:21`), announced by `SensorEventSystem`.
- Announced events, through `ResponsesSystem::Take` (`engine/src/logic/ResponsesSystem.cpp`).
- Logic graphs, `logic.graph` data assets read by `ReadLogicGraph` (`engine/include/logic/graph/LogicGraphDesc.h`).
- Module dependencies: app, assets, authored, controller, core, ecs, gameplay_tags, math, physics, time, world, zone.

## 3. Outputs

- Verb invocations, through `VerbSequenceRunner` (`engine/include/logic/VerbSequenceRunner.h:37`): consumed by every module that declares verbs.
- Use targets, `FindUseCandidate` (`engine/include/logic/InteractUse.h:48`): consumed by the interact verb, `InteractUseOperations` (`engine/include/logic/InteractUse.h:53`).
- Compiled sequences, `CompileVerbSequence` (`engine/include/logic/VerbSequenceCompiler.h:19`): consumed by responses.
- Compiled graphs, `CompileLogicGraph` (`engine/include/logic/graph/LogicGraphCompiler.h`): one table of steps, with the graphs it runs unfolded into it.

## 4. Central decisions

- `ResponsesSystem::RunQueue` (`engine/src/logic/ResponsesSystem.cpp:323`): runs admitted activations in order within the tick's budget.
- `ResponsesSystem::Judge` (`engine/src/logic/ResponsesSystem.cpp:154`): decides whether an occurrence finds a ready binding on its subject.
- `LogicStepKinds` (`engine/src/logic/steps/LogicStepKinds.cpp`): every kind of step there is; the reader, compiler and runner know none by name.
- `LogicStepMember` (`engine/include/logic/steps/LogicStepMember.h`): what each kind of step is written with, which its reader refuses anything beside and the editor lays out.
- `RunLogicFlow` (`engine/src/logic/steps/LogicStepRun.cpp`): which step follows one that was done, or that failed.
- `LogicStateShape::Check` (`engine/src/logic/graph/LogicStateShape.cpp`): whether every step of a state is reached and every loop waits.

## 5. Invariants

- Many activators run in identity order and commands in authored order: `ResponsesFixture.ManyActivatorsRunInIdentityOrderAndCommandsInAuthoredOrder` (`test/runtime/ResponsesTests.cpp`).
- A fast crossing still enters and exits: `ResponsesFixture.AFastCrossingStillEntersAndExits` (`test/runtime/ResponsesTests.cpp`).
- A client runs nothing: `ResponsesFixture.AClientRunsNothing` (`test/runtime/ResponsesTests.cpp`).
- Activations past the budget wait for the next pass in order: `ResponsesFixture.ActivationsPastTheBudgetWaitForTheNextPassInOrder` (`test/runtime/ResponsesTests.cpp`).
- Every way round a loop waits: `LogicGraphReading.EveryWayRoundWaits` (`test/runtime/LogicGraphTests.cpp`).
- A graph is taken at each limit and refused past it: `LogicGraphMeasuring.TakesAGraphAtEachLimitAndRefusesOnePast` (`test/runtime/LogicGraphTests.cpp`).
- Only the authority uses: `InteractUse.OnlyTheAuthorityUses` (`test/runtime/InteractUseTests.cpp`).

### Unchecked

- None identified in this pass.

## 6. Size

- 13,145 lines in 135 files.
- No function is over CCN 15; the highest is `ResponseSetStore::Intern` (`engine/src/logic/ResponseSet.cpp:138`).

## 7. Docs that contradict the code

- None found.
