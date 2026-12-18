# Sencha

**A C++20 engine and level editor for small teams making ambitious 3D games.**

Sencha pairs a brush-based level editor with a runtime built for first-person
shooters, survival horror, platformers and small multiplayer games. Block out a
room, press Play, and you're standing in it.

Sencha is pre-1.0 and constantly undergoing changes.

## Try it

```sh
cmake --preset dev
cmake --build --preset dev --parallel
./build/bin/kyusu --project templates/fps/project.senchaproj
```

Cook, then Play. You'll need SDL3, the Vulkan SDK and a few other
dependencies first. See [building](docs/building.md).

## Make a game

Copy a template from [`templates/`](templates/README.md) (fps, arena,
platformer, horror or blank) and build it against the engine. From there, start
with [Game modules](docs/gameplay/game-module.md).

Everything else is in [the docs](docs/readme.md).

## License

[Apache 2.0](LICENSE)
