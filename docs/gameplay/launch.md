# Launching a game

A game process is told what it runs. It never looks for a module, and it never looks for
content from the folder it was started in, so a game runs the same from a terminal, an icon
or a service.

**Files:** `app/LaunchDescriptor.h` (what is run), `app/GameHost.h` (running it),
`app/ShippedGame.h` (a shipped game's whole program), `app/HostArguments.h` (the flags every
game takes), and the repository's `app/` (the development host).

## The descriptor

A shipped game has `launch.json` beside its executable:

```json
{
  "app": { "id": "tea-house", "name": "Tea House", "version": "1.2", "build": "9f3c21a" },
  "module": "game.so",
  "content": ["shared.spak", "client.spak"],
  "mods": false
}
```

| Field | | |
|---|---|---|
| `app` | | What the game is, in place of what its `OnConfigure` says. Left out, the game names itself |
| `app.id` | required in `app` | The folder its settings, saves and logs go in. Lower-case letters, digits and single dashes. Changing it leaves a player's saves behind |
| `app.name` | required in `app` | What a player sees, the window's title included |
| `app.version` | | The game's own version, not this format's |
| `app.build` | | Which build of that version, in place of the one the program carries |
| `module` | required | The game's library |
| `content` | required | Folders and packages (`.spak`) in mount order, after the engine's own content. A later one replaces what an earlier one holds. May be empty |
| `mods` | | Whether the game takes mods. Nothing acts on it yet |

- Relative paths are from the descriptor's folder.
- A field that is missing, unknown, empty or of the wrong kind is refused by name, and the
  game does not start.
- A tool writes the file; nobody edits it. `sencha_game_executable` writes one where a game is built, and
  `scripts/package_bundle.sh` one for each bundle, which leaves `app` out for a project that states no `id`.
- It has no format version. It ships beside the one executable that reads it, and the two are replaced together.

`ParseLaunchDescriptor` opens no file. `ReadLaunchDescriptor` reads one, and
`LaunchDescriptorFile` says where a game's own is.

## A game's own executable

`sencha_game_executable` (`cmake/SenchaGameExecutable.cmake`, installed with the SDK) builds the
program a player starts:

```cmake
sencha_game_module(game SOURCES src/TeaHouse.cpp)
sencha_game_executable(game_program MODULE game PROJECT project.senchaproj)
```

In the build folder it has a `launch.json` for the project's own content, so it runs as soon as it is built and its
levels are cooked:

```sh
./build/tea-house +map levels/room
```

It is a few lines over the engine (`RunShippedGame`): it reads the `launch.json` beside it and
runs the game. What the game is comes from its project file:

| `project.senchaproj` | |
|---|---|
| `id` | required here. Names the program's file, and is `app.id`, so it follows the same rule. |
| `name` | What a player sees |
| `version` | The game's own. Any text. Windows also shows it as four numbers, which are those it begins with |
| `icon` | A `.ico` beside the project, for the program's file on Windows |

- **Choosing an `id` for a game that has players:** it has to be the folder their saves are
  already in, which is the name in `OnConfigure` in lower case with a dash for every run of other
  characters. Kyusu's Play uses the `id` too. A project without one is left to name itself, and
  only building the program asks for it.
- A project made from a template gets an `id` from its own name, or from its folder's when the name has no letter
  from a to z and no digit.
- A game that will not start says why on standard error, and in a message box unless it was
  started with `--headless`.
- On Windows the program opens no console. Started from one, it writes there.

[building.md](../building.md), "A shipping build", has the folder a player gets, build ids and symbols.

## Who decides what

`ConfigureGameHost` makes the process's `EngineConfig` in this order, so the launch has the
last word:

1. The engine's defaults.
2. The game's `OnConfigure`.
3. The launch: its identity when it states one, its content roots, where the process may
   write, the `SENCHA_*` environment overrides, and last everything `--headless` means.

A game cannot give itself a window in a headless process or mount a folder the launch did
not name. Its `App.Name` counts when the launch states no `app`.

## Flags every game takes

| Flag | |
|---|---|
| `--headless` | No window, no graphics, no player and no pause shell ([building.md](../building.md), "Headless") |
| `--settings <dir or none>` | Where settings are saved. A headless process saves none unless told to |
| `--saves <dir or none>` | Where saved games go, the same |
| `--logs <dir or none>` | Where log files go. A headless process keeps them too |

Everything else on the command line is the console's (`+map`, `+set`).

`RunGameHost` takes a descriptor and these flags, and runs the game: it checks that each content root is there,
loads the module, configures, runs, and unloads the module after the engine is gone. It
returns 1 and says why when a root or the module is missing. What the program adds is in
`HostProgram`: its build id, its own systems, and where a failure is reported, which is standard error
unless it says otherwise. A headless
process turns SIGINT and SIGTERM into an ordinary exit and reads console lines from its
standard input; the handlers it found are put back when it returns.

## The development host

`app` runs any game:

```sh
app --game build/game.so --content-root assets +map levels/room
```

- `--game <module>` names the module. `--content-root <folder or package>` is given once for
  each root, in mount order. These are typed by a person, so a relative one is from the folder
  they are in.
- With a `launch.json` beside `app`, each flag replaces what the file says and the rest stands.
  The file has to be right even when the flags replace all of it.
- `--app-id`, `--app-name` and `--app-version` say what the game is. Without an id it names itself, and a game that
  does not, as the templates do not, shares the folder `sencha-application` with every other. Its own program never does.
- With neither it says what to pass and returns 2. With no content root it says so and runs
  with the engine's own content alone.
- Built with the cook, it also reloads edited source files while it runs.

Kyusu's Play starts `app` with the project's module, every one of its content roots as an
absolute path, and what the game is when the project states an `id` (`ProjectLaunchFlags`). It says what is missing before it starts anything.
