# app

Snapshot `97ed48e4` (2026-10-30). Layer: world and frame.

## 1. Frame phases

- Every phase: `Engine::RegisterFramePhases` (`engine/src/app/EngineFramePhases.cpp:105`) registers all engine work into the `FrameDriver`, and `EngineSchedule` lanes are run from those registrations.
- `ExtractRender`: `RunExtractRender` (`engine/src/app/EngineFramePhases.cpp:1151`) runs `DefaultRenderPipeline` (`engine/src/app/Engine.cpp:174`).
- `ScheduleTicks`: `RunPreSimulate` (`engine/src/app/EngineFramePhases.cpp:768`) runs `PauseInputSystem` in a host with a window or the application shell, after `Engine::ApplyPauseRequests` (`engine/src/app/Engine.cpp`) has told `PauseState` about the overlay and the session.

## 2. Inputs

- A `Game` implementation (`engine/include/app/Game.h:24`), in-tree or loaded as a module by `GameModuleLoader` (`engine/include/app/GameModuleLoader.h:39`).
- Engine config, content roots and the command line, through `RuntimeContent` (`engine/include/app/RuntimeContent.h:40`).
- Module dependencies: 33 engine modules; app is the integration root.

## 3. Outputs

- `Engine` (`engine/include/app/Engine.h:83`): owns services, the frame loop, the unified world, the schedule and worker lanes; consumed by games and editors.
- `EngineSchedule` (`engine/include/app/EngineSchedule.h:64`): the ordered system list every engine module registers into.
- The material shader catalog, filled by `Game::OnRegisterMaterialShaders` (`engine/include/app/Game.h:104`) before content loads: consumed by render through `MaterialCache::Shaders`.
- Phase contexts such as `ZoneResidencyContext` (`engine/include/app/GameContexts.h:74`): the structs scheduled systems receive.
- Whether the game is paused, `PauseState` (`engine/include/app/PauseState.h`), and `PauseMenuModel` (`engine/include/app/PauseMenuModel.h:64`): consumed by the pause menu, `engine/include/app/PauseMenu.h`.

## 4. Central decisions

- `Engine::Run` (`engine/src/app/Engine.cpp:1014`): startup, the frame loop and shutdown for a game.
- `EngineSchedule::Init` (`engine/include/app/EngineSchedule.h:87`): resolves declared ordering edges into each lane's run order.
- `DescribeGameModuleAbiMismatch` (`engine/src/app/GameModuleLoader.cpp:38`): accepts or refuses a game module by comparing ABI fingerprints.
- `PauseState::Apply` (`engine/include/app/PauseState.h`): suspends input and the simulation to match what the menu and the debug overlay ask for (`docs/gameplay/pause.md`).

## 5. Invariants

- Ordering edges apply within a lane: `EngineScheduleTest.DependencyOrderingAppliesWithinPhase` (`test/core/EngineScheduleTests.cpp`).
- Init runs in registration order and shutdown in reverse: `EngineScheduleTest.InitAndShutdownUseRegistrationAndReverseOrder` (`test/core/EngineScheduleTests.cpp`).
- An edge naming an unregistered system is fatal: `EngineScheduleOrderingDeath.AnEdgeNamingAnUnregisteredSystemDies` (`test/core/EngineScheduleTests.cpp`).
- A module with a different ABI is refused: `GameModuleLoader.RefusesAbiMismatch` (`test/runtime/GameModuleLoaderTests.cpp`).
- The module descriptor layout is frozen: `ModuleAbi.DescriptorLayoutIsFrozen` (`test/runtime/ModuleAbiLayoutTests.cpp`).
- The game stays paused until the menu and the overlay have both let go: `PauseStateTest.EitherOfTwoPausesOutlivesTheOther` (`test/runtime/PauseStateTests.cpp`).
- A paused host goes on simulating for its session: `NetSessionFrame.APausedHostKeepsSimulatingForItsSession` (`test/runtime/NetSessionFrameTests.cpp`).
- Back-routing bands hold regardless of registration order: `BackRouterTest.BandOrderHoldsRegardlessOfRegistrationOrder` (`test/runtime/BackRouterTests.cpp`).

### Unchecked

- A Release game module loads against a Release engine: the fingerprint folds in the debug bit (`engine/include/app/GameModuleAbi.h:89`), and `.github/workflows/ci.yml` builds only Debug.

## 6. Size

- 10,265 lines in 51 files.
- CCN 64 `Engine::Run` (`engine/src/app/Engine.cpp:1014`); CCN 62 `Engine::RegisterNetFramePhases` (`engine/src/app/EngineFramePhases.cpp:168`); CCN 42 `Engine::RegisterPresentationFramePhases` (`engine/src/app/EngineFramePhases.cpp:958`).

## 7. Docs that contradict the code

- `docs/gameplay/pause.md:306` says `UiPreviewModelTests` checks the shell sidecar; no such test exists in the tree.
