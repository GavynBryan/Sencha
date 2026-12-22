# The options menu

Status: current architecture (2026-12).

The settings a player is offered, grouped in sections. The engine's own menu shows a tab per
section. Another game can make each section a page, or list them all under headings, by shipping
another document: what is offered and how it is laid out are kept apart.

| Concern | Owner |
|---|---|
| Which settings, their controls and their sections | `data/options.sdata`, an `options.catalog` (`core/console/OptionsCatalog.h`) |
| What this host can offer of them, and writing a change | `OptionsModel` (`app/OptionsModel.h`) |
| What a document is given and may ask for | `DescribeOptionsScreen` (`app/OptionsScreen.h`) |
| Tabs, pages or headings | the document, `ui/options.rml` |
| Opening it from the pause menu, and Back | `PauseMenu` ([pause.md](pause.md)) |
| A setting's value | its cvar |

## Changing what is offered

A game replaces the engine's catalog by shipping its own `assets/data/options.sdata`:

```json
{
    "key": "audio",
    "label": "Audio",
    "rows": [
        { "label": "Master Volume", "cvar": "audio.volume", "control": "range" },
        { "label": "Mute When Unfocused", "cvar": "audio.mute_unfocused", "control": "toggle" }
    ]
}
```

| `control` | Changes | Takes |
|---|---|---|
| `range` | a number | `min`, `max` and `step`: 0, 1 and 0.05 unless given |
| `choice` | anything | `choices`, each a `label` the player reads and the `value` it stands for |
| `toggle` | a yes-or-no setting | nothing: it reads Off and On |

**A row is offered only while its cvar is registered**, and a section only while it has a row to
offer. So a host with no mixer has no volume, and one catalog serves every host. The Options entry
itself goes when nothing is offered. A row whose cvar is of a kind its control cannot change is
shown without one.

The catalog is a chosen few, not every archived cvar: most of those are engine tuning. It is read
each time the options menu opens, so an edit to it shows the next time.

### Rows only code can make

A game whose settings are not known until it runs registers them, from `OnStart`, beside the
`Bool` cvar this one changes:

```cpp
engine.Options().RegisterRows("game.hud", "hud", { { .Label = "Compass", .CVar = "hud.compass", .Control = OptionControl::Toggle } });
```

- The owner is the string the console uses for the game's cvars. `UnregisterOwner` takes its rows
  back, and the engine takes back every row when the run ends.
- A section the catalog lacks is added at the end, with its key as its label. To label or place it,
  list it in the catalog, with no rows if need be.
- A fourth argument names the cvar to follow. The engine puts a slider for each of the game's audio
  buses after `audio.volume` this way ([audio](../audio/runtime.md)).
- A setting that already has a row keeps that one: the catalog's, or the first registered.

The options menu is filled in as it opens and after each change made in it. Code that changes a
setting or its rows while it is open calls `PauseMenu::MarkModelChanged`.

## Changing how it is laid out

A document gets two lists and a value beside its `title` and `hint`, and raises one action:

| Name | |
|---|---|
| `sections` | `key` and `label` of each section on offer |
| `rows` | every row of every section: `key` is its cvar, `group` its section's key. `label`, `value`, `control`, `editable`, `choices`, and `number`, `min`, `max` and `step` for a slider, are a `UiRow`'s |
| `active_section` | the section being shown. The document writes it; empty until it does, unless a game opened the menu at a section |
| `options_set(row.key, ev.value)` | a control changed |

Tabs, as the engine's document has them, treat empty as the first section:

```html
<div class="tab" data-for="section : sections" data-event-click="active_section = section.key">{{section.label}}</div>
<div data-for="row : rows" data-if="row.group == (active_section == '' ? sections[0].key : active_section)">...</div>
```

A page per section treats empty as the list of them:

```html
<div data-if="active_section == ''">
    <div data-for="section : sections" data-event-click="active_section = section.key">{{section.label}}</div>
</div>
<div data-for="row : rows" data-if="row.group == active_section">...</div>
```

Back leaves the options menu from either. For Back to return to a list, put the sections on the
pause menu instead, each an entry that opens its own page:

```cpp
menu.Remove(kPauseOptions);
const PauseCommandId audio = menu.Add("Audio", [&engine](PauseMenuContext&) { engine.OpenOptions("audio"); });
menu.MoveBefore(audio, kPauseExit);
```

A game's document is found under the engine's name, `ui/options.rml`, or under any name given to
`PauseMenuModel::SetOptionsPage`. Kyusu's UI Preview shows one without the game, from the
`options.preview.json` beside it; `UiPreviewModelTests` checks that the engine's declares what the
engine does.

## What RmlUi does that a document has to allow for

- **Hide rows, never swap them.** A slider given another setting's bounds clamps its value to them
  and reports that as a change, to whichever setting it now stands for. Every row therefore stays in
  the list with controls of its own, and `data-if` hides the ones not being shown. When rows come or
  go while the menu is open, the page empties the list for a frame, so that none is reused.
- **A slider starts at 0.** RmlUi applies its bounds before its value, and one whose minimum is
  above 0 reports that minimum as a change on the way. `OptionsModel` therefore gives every slider
  bounds of 0 and its number of steps, and `row.value` is the setting it stands at, as text.
- **A change carries its value.** The value reaches the model and the action in no defined order, so
  the action passes `ev.value`.
- **Controls report as they are filled in.** `OptionsModel::Apply` writes nothing when a control
  reports what it was given. This holds for a stored value off a slider's step, which shows as the
  nearest one, and for a value no choice stands for, which is listed as itself.
- **`&&` and `||` evaluate both sides.** `?:` does not.

A slider applies as it is dragged. The settings file is written once, as the menu closes.
