# The debug overlay

The console and the engine's diagnostic windows, drawn with Dear ImGui over
whatever a game or Kyusu is showing. The grave key opens and closes it, as does
the `console.open` cvar. It ships in every build with Vulkan; a host that does
not want it sets `EngineConfig.Console.UiEnabled = false`.

The first time, it opens with the console alone, ready to type in. After that it opens
with the windows the last run left ([between runs](#between-runs)). The toolbar along
the top has a toggle for every window and says at its right end whether the game is
paused or live. Right-clicking a window opens a menu; choosing "Keep on screen while
playing" there leaves the window up, where it is, after the overlay closes, and
choosing it again undoes that. The toolbar marks a kept window with a star.

| File | Owns |
|---|---|
| `debug/DebugService.h` | Whether the overlay is open. Knows nothing of ImGui or SDL. |
| `debug/DebugOverlayMode.h` | The three ways the overlay can be on screen, and which takes input. |
| `debug/DebugOverlayInput.h` | Which of the window's events the overlay takes, and when it lets go. |
| `debug/DebugOverlayView.h` | Drawing the toolbar and the windows. |
| `debug/DebugOverlayToolbar.h` | The bar across the top: its toggles, and the paused or live readout. |
| `debug/DebugOverlayColors.h` | The palette: every colour the overlay uses, by what it is for. |
| `debug/DebugOverlayStyle.h` | ImGui's font, sizes and colours. |
| `debug/DebugUiScale.h` | How large it is all drawn. |
| `src/debug/DebugWindowFrame.h` | The metal frame and title strip of a window. |
| `src/debug/DebugMetalShapes.h` | The edges, lines and brackets the metal is drawn with. |
| `src/debug/NamedValueTable.h` | Names and numbers in lined-up columns, for a panel's contents. |
| `debug/DebugWindowSet.h` | Which windows are open, which are pinned and where each stands. |
| `debug/DebugWindowJson.h` | Turning those windows into JSON and back. |
| `debug/DebugWindowFile.h` | The file they are kept in between runs. |
| `debug/DebugWindowPlacement.h` | Where a window opens. |
| `debug/IDebugPanel.h` | What a panel says about its window, and what it draws inside. |
| `debug/ImGuiSdlInput.h` | Turning SDL events into ImGui's, and ImGui's wishes into SDL calls. |
| `debug/ImGuiDebugOverlay.h` | The render feature: the ImGui context and its Vulkan backend. |
| `platform/WindowTextInput.h` | Who has text input on in each window. |

## Windows

**A panel fills a window; the overlay owns it.** `IDebugPanel::Describe` gives the
window's id, title and default size, and `DrawContents` draws the inside. The panel
never calls `ImGui::Begin`, so every window has the same close button, menu and
placement, and none can be drawn while it should not be. A game adds its own with
`Engine::AddDebugPanel`.

**The id is the window.** A second panel with an id already taken is refused, with an
error in the log. ImGui is given `title###id` and goes by what follows the
`###`, so a title that changes keeps its window. Where the window stands, and whether
it is open and pinned, are remembered by id too.

**Pinned is not open.** A window shows while playing only if it is both
(`DebugWindowSet`). Closing one keeps its pin for the next time it opens.

**Windows open in free space.** `FindDebugWindowRect` looks for the nearest free
place to the top left corner the first time, and to where the window last was after
that, even in an earlier run. It leaves a gap between neighbours. With nothing free it
steps down and right, so that no title bar is covered.
An open window is then left where the person puts it. A screen too small for it moves
it over and makes it smaller, and when the screen has room again it goes back. The
default sizes of the console and the Timing window leave room for both at 1280 by 720.

**Opening tells every panel.** The view calls `IDebugPanel::OnOverlayOpened` when
`DebugService::TimesOpened` has changed since it last drew. A count catches every way
in, `console.open` included, and an overlay closed and opened again between two
frames. The console uses it to raise its window and take the keyboard. No window
takes the focus just by appearing, or the last one drawn would take it from the
console.

**While playing, a window's contents are drawn disabled.** ImGui's `NoInputs` stops
the pointer, but a panel could still give the keyboard to one of its own fields. A
disabled field refuses it. The contents are not greyed out.

## Between runs

The windows are kept in `debug_windows.json`, in the same folder as the application's
`settings.json` ([settings](../gameplay/pause.md#settings-persistence)):

```json
{
  "windows": {
    "timing": {
      "open": true,
      "pinned": true,
      "x": 632,
      "y": 37,
      "width": 420,
      "height": 360
    }
  }
}
```

**No settings root, no file.** A host that leaves `EngineConsoleConfig::SettingsRoot`
empty reads and writes nothing. Kyusu, the tests, a headless host and
`app --settings none` all do.

**Read once, written when the overlay closes.** `Engine` reads the file as soon as the
overlay is set up, before the first frame, so a window kept on screen is there from the
start with the overlay closed. It writes each time the overlay closes and when the run
ends, and only if a window has changed since. The write is on the main thread and waits for the
disk, at the moment play resumes. Two programs with one file overwrite each
other, as they do with `settings.json`: the last one to write wins. A write that fails
is a warning in the log and is tried again at the next closing.

**Rectangles are those of scale 1**, as a panel's `DefaultSize` is. `DebugOverlayView`
multiplies by the scale in use when it places a window and divides when it notes where
one was put, so everything outside it deals in one unit, and a window saved at scale 2
comes out half as many pixels wide at scale 1.

**The file keeps what the person chose, not what fitted.** On a display too small for a
window it is drawn moved and made smaller, as when a running game's window shrinks, and
the saved rectangle stays until the person moves the window.

**Every window that has ever been open is written**, whether or not this run has a panel
for it. `DebugWindowSet` holds the layouts by id, so a panel added long after the file was
read finds its window there, and one that only another game mode adds is not lost. A
layout with no panel shows nothing: pinned or not, it does not keep the overlay drawing.

**What cannot be understood is left out.** A file that is not JSON, or has no `windows`,
gives one warning and the default windows, and stays as it is until a window changes. An
entry with a field missing or out of range is skipped without a word.

**Not kept:** which window has the focus, because the console takes it at every opening;
and whether a window is collapsed to its title strip, so each comes back opened out.

ImGui can save windows itself, in `imgui.ini`, but that is turned off. It holds the
pixels last drawn at one scale on one display, and knows nothing of open, pinned or where
a window would go with more room. The overlay has all of that as plain data.

## Look

A terminal in a metal case: frames, title strips and the toolbar are gunmetal with a
light edge above and left and a dark one below and right; text stands on near-black
glass set into them. Square corners throughout.

**Colours are named for what they mean** (`DebugColors`), written as sRGB hex and kept
linear, because the swapchain encodes to sRGB as it is written. A panel, a game's
included, takes a name from there and never writes a colour of its own;
`scripts/check_ui_colors.sh` fails on a literal in the engine's panels or CubeDemo's.

| Colour | Means |
|---|---|
| `Text` (phosphor green) | Ordinary text and numbers |
| `Dim` | Names beside numbers, hints, what is off, debug log lines |
| `Good` | Something went right; the star of a window kept on screen |
| `Warning` (amber) | Look at this. Also the paused readout |
| `Error` (red), `Critical` (magenta) | Something failed; the process cannot go on |
| `Live` (cyan) | Focus, selection, an open window's toggle, the live readout |
| `Glass`, `Well` | What text and input stand on |
| `Metal`, `LightEdge`, `DarkEdge`, `Engraving` | The case, and the lettering on it |

**One font, in whole multiples.** The text is ImGui's built-in bitmap font, 13 pixels
high times a whole number, so it is never blurred. `debug.ui.scale` is that number,
from 1 to 4; 0, the default, takes the nearest whole number to the display's scale.
Sizes and the windows' rectangles scale with it. The font is uploaded once, so
a change takes effect at the next start. A size in drawing code is multiplied by
`DebugUiUnit()`.

**A window kept on screen while playing has no metal.** Its background lets the game
through, its title strip is one thin line, and it has no buttons.

**Decoration is cheap.** A window's frame, title strip and brackets are flat rectangles
in the window's own draw list, so they add vertices and no draw calls: 80 vertices a
window, 116 for the focused one, and 12 for one kept on screen while playing. Text in
the same windows takes thousands. Scanlines are on the title strip alone, one
rectangle every three pixels of its height; over a whole window they would cost
hundreds.

## Who hears an event

The overlay is the first consumer of `PlatformEventRouter`
([input routing](../ui/architecture.md#6-input)) and hears the primary window
only. `DebugOverlayMode` says whether it takes part:

- **Hidden**: ImGui hears nothing, draws nothing and does no work. Every event
  goes on to the surfaces below.
- **Passive**: the overlay is closed and at least one open window is pinned. Those
  windows are drawn, with no toolbar. ImGui still hears nothing, so a click or a key
  reaches the game even with a window under the pointer. Nothing is paused and the
  game keeps the pointer.
- **Interactive**: the overlay is open. ImGui hears the pointer, keys and text, and
  the overlay claims them.

`TakesInput(mode)` is true for Interactive alone. Everything that treats an open
overlay differently asks it: event routing, Back, the pause, pointer capture,
`InputFrame::UiCapture`, pointer shape and text input.

**ImGui must never hear half a gesture.** The router gives a whole gesture,
release included, to whoever claimed its press. If ImGui were told about a press
the overlay did not claim, the release would go elsewhere. ImGui would go on
believing a button is down that it does not own, and refuse hover and clicks
everywhere until the window lost focus. So ImGui hears an event exactly when the
overlay may claim it, never "just in case".

**The mode is worked out, not stored.** `DebugOverlayInput::Mode` reads
`DebugService` and the pinned windows every time, because a console command can
open or close the overlay with no event. What is remembered is only whether the
overlay took input when ImGui was last brought in line with it. The two are
compared at each event, once after the frame's events, before the engine decides on
pointer capture and publishes `InputFrame::UiCapture`, and again before ImGui's frame.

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

It needs no window to run, and `DebugOverlayView` needs no renderer, so
`test/runtime/DebugOverlayInputTests.cpp` and `DebugOverlayViewTests.cpp` drive the
real router and a real ImGui context with no desktop.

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
