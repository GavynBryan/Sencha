# The debug overlay

The console and the engine's diagnostic panels, drawn with Dear ImGui over
whatever a game or Kyusu is showing. The grave key opens and closes it, as does
the `console.open` cvar. It ships in every build with Vulkan; a host that does
not want it sets `EngineConfig.Console.UiEnabled = false`.

| File | Owns |
|---|---|
| `debug/DebugService.h` | Whether the overlay is open. Knows nothing of ImGui or SDL. |
| `debug/DebugOverlayInput.h` | Which of the window's events the overlay takes, and when it lets go. |
| `debug/ImGuiSdlInput.h` | Turning SDL events into ImGui's, and ImGui's wishes into SDL calls. |
| `debug/ImGuiDebugOverlay.h` | The render feature: the ImGui context, its Vulkan backend, the panels. |
| `platform/WindowTextInput.h` | Who has text input on in each window. |

## Who hears an event

The overlay is the first consumer of `PlatformEventRouter`
([input routing](../ui/architecture.md#6-input)) and hears the primary window
only. `DebugOverlayMode` says whether it takes part:

- **Hidden**: ImGui hears nothing, draws nothing and does no work. Every event
  goes on to the surfaces below.
- **Interactive**: ImGui hears the pointer, keys and text, and the overlay claims
  them.

**ImGui must never hear half a gesture.** The router gives a whole gesture,
release included, to whoever claimed its press. If ImGui were told about a press
the overlay did not claim, the release would go elsewhere. ImGui would go on
believing a button is down that it does not own, and refuse hover and clicks
everywhere until the window lost focus. So ImGui hears an event exactly when the
overlay may claim it, never "just in case".

**The mode is worked out, not stored.** `DebugOverlayInput::Mode` reads
`DebugService` every time, because a console command can open or close the overlay
with no event. What is remembered is only the mode ImGui was last brought in line
with. The two are compared at each event and once after the frame's events,
before the engine decides on pointer capture and publishes
`InputFrame::UiCapture`.

**Letting go is complete.** When the overlay stops being interactive,
`ImGuiSdlInput::EndInteraction` drops ImGui's held keys and buttons, its unread
input, its active widget and any open popup, and gives back text input and the
pointer's shape. Whatever was held is released to somebody else, so ImGui starts
clean the next time. The router's `GestureEnded`, sent when the window goes away
during a drag, clears the held input the same way.

**The toggle key's own character is dropped.** SDL sends it after the key press,
in the same pump, so text is claimed and thrown away until that pump ends. This
covers the closing press too, whose character would otherwise reach a text field
under the overlay. No character is filtered: a keyboard layout that types a
backtick with another key can still do so.

## What it does to the game behind it

An open overlay asks `PauseState` to pause, as `PauseSource::Diagnostics`
([who can pause](../gameplay/pause.md#who-asks-and-what-for)). Gameplay input is
always quiet while it is open. The simulation stops too, unless
`console.pause_on_open` is false or a network session is live. Closing it resumes
the game, unless the pause menu is also open.

A process with no overlay is never paused by `console.open`.

## Escape

Escape is the shell's Back action. The overlay takes it ahead of the pause menu
([Back](../gameplay/pause.md#back-is-routed-pause-is-the-fallback)), as do Start on
a pad and whatever a game binds Back to:

- **One Escape closes the overlay**, even from a text field. The text in the field
  stays as it was typed. ImGui alone would put back the old text, but it never
  reads the key: closing drops the input it has not read.
- **Unless an ImGui popup is open.** Then the popup closes and the overlay stays.
  The overlay closes it, because ImGui would only do so for the Escape key and not
  for a pad. With one popup inside another, each press closes one.
- **Only while the primary window has focus.** Back is worked out from the keyboard
  as a whole, so the overlay would otherwise hear Escape pressed in another of
  Kyusu's windows.

Back is an action, not a character. In a game that binds it to a letter, typing
that letter into the console closes the overlay.

## Why not ImGui's own SDL backend

`imgui_impl_sdl3.cpp` is written for an application that belongs to ImGui. Here
ImGui is a guest in a window the engine runs. Every frame that backend captures
the mouse and shows the cursor, which fights the engine's pointer capture. It
opens gamepads, sets process-wide SDL hints, and keeps a record of held buttons
that nothing outside it can clear. It also sends a click without its position, so
a click with no motion before it misses. `ImGuiSdlInput` does none of these.

It needs no window to run, so `test/runtime/DebugOverlayInputTests.cpp` drives
the real router and a real ImGui context with no desktop.

## Text input

SDL has one text input switch per window, and both authored UI and ImGui have
text fields. `WindowTextInput` is the only caller of `SDL_StartTextInput`,
`SDL_StopTextInput` and `SDL_SetTextInputArea`. Each side holds and releases; a
window has text input while anyone holds it, and the input method's candidates
sit at the caret of whoever asked last. Holds name the window by its SDL id,
which is never used twice, so a window destroyed with a field active cannot leave
a later one without text input. With two direct callers, a menu closing
its field would turn text input off under an active console field, and ImGui would
not ask again.
