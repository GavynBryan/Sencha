# debug

Snapshot `97ed48e4` (2026-10-30). Layer: presentation.

## 1. Frame phases

- `PumpPlatform`: the overlay is offered primary-window events through `DebugOverlayInput::HandleEvent` and settles its mode in `EndEventPump` (registered and called in `engine/src/app/EngineFramePhases.cpp`).
- `Render`: `ImGuiDebugOverlay` (`engine/include/debug/ImGuiDebugOverlay.h`) is an `IRenderFeature`. When the renderer records it has `DebugOverlayView` (`engine/include/debug/DebugOverlayView.h`) draw the toolbar and open windows, or only the pinned windows while the overlay is closed.
- `ExtractRender`: debug lines are copied by `ExtractDebugLines` (`engine/include/render/extract/DebugLineExtraction.h:23`).

## 2. Inputs

- Panels added by app (`engine/src/app/Engine.cpp`), each an `IDebugPanel` (`engine/include/debug/IDebugPanel.h:22`), reading net, navigation, perception, movement, render and timing state.
- Lines drawn by gameplay into `DebugLineChannels` (`engine/include/debug/DebugLines.h:42`).
- SDL events, as `ImGuiSdlInput` (`engine/include/debug/ImGuiSdlInput.h`) tells them to ImGui.
- Module dependencies: assets, attributes, core, ecs, gameplay_tags, graphics, math, movement, navigation, net, perception, physics, platform, profiling, render, runtime, time, world.

## 3. Outputs

- The ImGui overlay and console, `DrawConsoleView` (`engine/include/debug/ConsoleView.h:33`).
- Debug line geometry, `DebugLineList` (`engine/include/debug/DebugLines.h:21`): written by navigation and perception, copied out by render extraction.
- A pause, while the overlay is open: app asks `PauseState` for it (`DebugOverlayPauseRequest`, `engine/include/app/PauseState.h`).
- Pointer shape and text input of the primary window while the overlay is open: `ImGuiSdlInput`, the latter through platform's `WindowTextInput`.

## 4. Central decisions

- `DebugOverlayInput::HandleEvent` (`engine/src/debug/DebugOverlayInput.cpp`): decides which events the overlay takes (`docs/debug/overlay.md`).
- `DebugWindowSet::Shows` (`engine/src/debug/DebugWindowSet.cpp`): decides whether a window is on screen, from its open and pinned flags and the overlay's mode.
- `FindDebugWindowRect` (`engine/src/debug/DebugWindowPlacement.cpp`): decides where a window opens.
- `DrawConsoleView` (`engine/src/debug/ConsoleView.cpp:156`): draws the console log, history and completion.
- `NetStatsPanel::DrawContents` (`engine/src/debug/NetStatsPanel.cpp:84`): lays out traffic and session state.
- `NavAgentPanel::DrawContents` (`engine/src/debug/NavAgentPanel.cpp:45`): lays out agent orders, routes and failures.

## 5. Invariants

- A click made while the overlay is closed leaves ImGui with no button down: `EveryButton/DebugOverlayClosedClickTest.LeavesImGuiWithNoButtonDown` (`test/runtime/DebugOverlayInputTests.cpp`).
- Closing the overlay lets go of every held button: `DebugOverlayInputTest.AButtonHeldAcrossACloseIsUpWhenItOpensAgain` (`test/runtime/DebugOverlayInputTests.cpp`).
- Escape closes an open popup, then the overlay: `DebugOverlayInputTest.BackClosesAPopupBeforeTheOverlay` (`test/runtime/DebugOverlayInputTests.cpp`).
- The game hears no keys while the overlay is open: `DebugOverlayPauseTest.TheGameHearsNoKeysWhileTheOverlayIsOpen` (`test/runtime/DebugOverlayPauseTests.cpp`).
- The overlay opens with the console alone, ready to type in: `DebugOverlayConsoleTest.OpeningShowsOnlyTheConsoleReadyToType` (`test/runtime/DebugOverlayViewTests.cpp`).
- A window kept on screen takes no click or key from the game: `DebugOverlayViewTest.TheGameGetsAClickAndAKeyOverAWindowKeptOnScreen` (`test/runtime/DebugOverlayViewTests.cpp`).
- A window kept on screen pauses nothing: `DebugOverlayPauseTest.AWindowKeptOnScreenPausesNothing` (`test/runtime/DebugOverlayPauseTests.cpp`).
- A closed overlay with nothing pinned gives ImGui no work: `DebugOverlayViewTest.AClosedOverlayGivesImGuiNoWork` (`test/runtime/DebugOverlayViewTests.cpp`).
- Windows open side by side while there is room: `DebugOverlayViewTest.WindowsOpenBesideEachOtherWhileThereIsRoom` (`test/runtime/DebugOverlayViewTests.cpp`).
- The toggle key types nothing: `DebugOverlayInputTest.TheToggleKeysCharacterIsNeverTyped` (`test/runtime/DebugOverlayInputTests.cpp`).
- A channel is found by name and keeps its lines until cleared: `DebugLines.AChannelIsFoundByNameAndKeepsItsLinesUntilCleared` (`test/runtime/DebugLineExtractionTests.cpp`).
- Extraction copies every channel into vertex pairs by depth: `DebugLines.ExtractionCopiesEveryChannelIntoVertexPairsByDepth` (`test/runtime/DebugLineExtractionTests.cpp`).
- A narrow cone stays inside its angle and range: `DebugLines.ANarrowConeStaysInsideItsAngleAndRange` (`test/runtime/DebugLineExtractionTests.cpp`).
- Bodies are drawn where they are, and only while asked: `PhysicsBodyLines.ShowThePartsOfACharacterWhereItsPoseHasThemAndOnlyWhileAsked` (`test/runtime/PhysicsBodyLinesTests.cpp`).
- Nothing is drawn until asked: `PerceptionDebugDraw.NothingIsDrawnUntilAsked` (`test/spatial/perception/PerceptionDebugDrawTests.cpp`).

### Unchecked

- What the panels show: tests draw the console and an empty `TimingPanel`, and no other panel.

## 6. Size

- 3,582 lines in 40 files.
- CCN 25 `NetStatsPanel::DrawContents` (`engine/src/debug/NetStatsPanel.cpp:84`); CCN 23 `NavAgentPanel::DrawContents` (`engine/src/debug/NavAgentPanel.cpp:45`); CCN 23 `RenderStatsPanel::DrawContents` (`engine/src/debug/RenderStatsPanel.cpp:26`).

## 7. Docs that contradict the code

- None found.
