# Code checks

Four checks hold the tree to decisions already made and point a reviewer at code
that may be doing too much or doing something twice. They read source only and
need no build, except the cognitive complexity report. None of them proves a design
is clean: the first two guard decisions, the last two say where to look.

| Check | Script | Catches | On a hit |
|---|---|---|---|
| Layering and confinement | `scripts/check_engine_layering.sh` | Code reaching across a boundary | Fails (ctest `engine_layering_directions`) |
| Complexity | `scripts/check_complexity.py` | Functions doing too much | Fails if a change made one worse, or left a baseline entry stale (ctest `complexity_ratchet`) |
| Special cases | `scripts/report_special_cases.py` | Generic code that knows a specific thing | Lists |
| Function catalogue | `scripts/function_catalogue.py` | A mechanism written twice | Lists |

Counts below were taken on `a6010346f`.

**In a game.** The last three read `engine/`, `cook/`, `level/` and `editor/` unless `--root` and `--trees`
name another tree, so a game runs the same checks over its own source, from the engine
checkout's `scripts/` or an SDK's `share/sencha/code-checks/`:

```sh
python3 scripts/check_complexity.py check --root ~/my-game --trees src tests
python3 scripts/function_catalogue.py groups --root ~/my-game --trees src
python3 scripts/report_special_cases.py origin/main --root ~/my-game --trees src
```

The baseline and the accepted list are the game's own, in its `scripts/`.
`sencha_game_complexity_test()` makes the first a ctest (`docs/gameplay/game-module.md`).

## Layering and confinement

`check_engine_layering.sh` holds one rule per boundary, each explained where it is
checked. Rules J, K and L guard the physics boundary:

- `physics/` includes nothing from `net/` or `prediction/`; `net/` includes nothing
  from `prediction/`, and from `physics/` only `physics/components/CharacterController.h`
  in `NetZoneStreaming.cpp`.
- A `PhysicsWorld` is used by value (constructed) only in `PhysicsStepSystem` and in
  the editor's animation and particle previews, which each own a small standalone
  world. Tests and benches are not scanned.
- `RigidBodyBinding` and `PawnStateReplay` name no vehicle, and nothing in the engine outside
  `physics/` names a vehicle type. The pull request that adds vehicle seats or prediction
  adds its directory.

Rule O keeps three trees in order: the engine includes nothing of `cook/`, neither
includes anything of `level/`, and `level/` includes nothing of `editor/`. Two ctests ask
about what was built. `scripts/check_engine_holds_no_cook.sh` (`engine_holds_no_cook`,
`engine_holds_no_level`) looks for either library's symbols in the engine's.
`scripts/check_level_opens_no_window.sh` (`level_opens_no_window`) looks for calls to SDL,
Vulkan or the engine's own window and device types in the level and the cook.

Third-party libraries and platform sockets are held to one place each by
`cmake/CheckConfinement.cmake` (`docs/building.md`, "Confined libraries").

```sh
bash scripts/check_engine_layering.sh .
```

The include rules match `#include`, indented or spaced (`#  include`), quoted or
angled, with or without leading directories (`"../net/X.h"`). Each rule was proved by
adding a violating include in each of those forms, or a construction, and watching
the script fail. Rules for types that do not exist yet (the predictor) are
added by the pull request that creates them.

## Complexity

Cyclomatic complexity from [lizard](https://github.com/terryyin/lizard) over
`engine/`, `cook/`, `level/` and `editor/`. A function over 15 must be listed in
`scripts/complexity_baseline.tsv`, and a listed function may not rise above its
count. Entries are keyed by file and qualified name, not line, so moving a function
inside its file keeps its entry; overloads share a key and are compared largest to
largest. Renaming a function or moving it to another file needs a regenerated
baseline, which a reviewer sees in the diff.

```sh
python3 scripts/check_complexity.py check        # what ctest runs
python3 scripts/check_complexity.py tighten      # record the functions that fell
python3 scripts/check_complexity.py regenerate   # rename or file move
```

`check` fails with `STALE` for a function now below its recorded count, gone, or at 15
or under, so the baseline never holds slack a later change could use to rise again.
`tighten` lowers or drops those entries and never raises or adds one; run it and
commit the baseline. A count can be lowered by cutting a
function into pieces only it calls. That is not an improvement, and a reviewer should
say so.

lizard is a pip package, not a build dependency. Install it in a venv outside the
tree (`python3 -m venv ~/.venvs/lizard && ~/.venvs/lizard/bin/pip install lizard==1.26.1`)
and configure with `-DSENCHA_LIZARD_EXECUTABLE=$HOME/.venvs/lizard/bin/lizard`, or put
it on `PATH`. Without it,
ctest reports `complexity_ratchet` as skipped, never as passed. CI installs the same
pinned version and also runs `check` directly in its own step, so a lizard that fails
to reach CMake cannot turn the ctest skip into a pass; another version may count differently, so bump the pin and
regenerate together.

On `a6010346f`: 597 functions over 15, 347 in `engine/` (7 in `physics/`, 2 in
`prediction/`) and 250 in `editor/`. The whole run takes about three seconds.

**Cognitive complexity**, clang-tidy's `readability-function-cognitive-complexity`,
weighs nesting and reads closer to how hard code is to follow. It is a report and
never fails:

```sh
scripts/run_cognitive_tidy.sh build                 # .cpp and .h files changed against origin/main
scripts/run_cognitive_tidy.sh build a.cpp b.h       # the files named
```

Like `run_render_tidy.sh` it needs a configured build directory for
`compile_commands.json`, and a built one for files that include generated headers.
A file that does not parse is named in the output. A changed header is named to
clang-tidy as a file of its own, so its inline functions are reported; it is analysed
with a neighbouring source file's compile command, so a header that is not
self-contained is named as not parsing. `--header-filter` is not used: it would also
report every unchanged header that a changed `.cpp` includes.

## Special cases

In this engine a special case is rarely inheritance. It is generic code asking about
one thing. `report_special_cases.py` lists, for a diff against a base ref:

- a new `dynamic_cast`;
- a function that gained a `bool` parameter, or a new one with one. A `Set...`
  function stores the value rather than picking a behaviour, so it is skipped;
- a switch on an enum that is also switched on elsewhere. The enum is read from the
  switch's first `case Enum::Value:` label, so a switch over an unscoped enum is not
  seen;
- an override with an empty body.

```sh
python3 scripts/report_special_cases.py origin/main   # this branch's changes since it left origin/main
python3 scripts/report_special_cases.py --all         # everything in the tree
```

On `a6010346f` with `--all`: 1 `dynamic_cast`, 371 functions with a `bool` parameter,
79 enums switched on in more than one place, 11 empty overrides. A rule that names a
type and fails, as the one for vehicles does, belongs in `check_engine_layering.sh`.

## Function catalogue

`function_catalogue.py` lists every function in `engine/`, `cook/`, `level/` and `editor/` from
universal-ctags output and the source text, with no build, in about five seconds.
For each it records:

- the normalised signature: parameter types sorted, with names, references, `const`
  and namespace qualifiers dropped, default arguments cut, an array parameter read as the pointer it is, and fixed-width
  integer aliases folded (`size_t` and `std::uint64_t` are both `u64`). A non-static member function counts
  its class as a parameter, so `Aabb3d::Intersects(const Aabb3d&)` and a free
  `Overlap(const Aabb3d&, const Aabb3d&)` match. A functor's call operator does not;
- the return type, normalised the same way;
- the body shape: tokens with comments and string literals stripped and every name
  replaced by a placeholder;
- the set of functions it calls.

It groups them three ways, because each finds what the others miss:

| Grouped by | Finds | On `a6010346f` |
|---|---|---|
| Body shape, identical, in more than one file | Copies with the names changed | 215 groups |
| Signature and return type | The same question answered by different code | 245 groups of 2 or more parameters |
| Calls, weighted toward rare callees (inverse frequency), over half alike | The same procedure with different types | 253 pairs |

In change mode the body shape grouping also lists a **near** shape: at least 60% of
four-token runs shared, the same return type and a length within 30%. Over the whole
tree that comparison is quadratic, so `groups` lists identical shapes only.

Matches that are meant to be alike are left out: overrides of one virtual, and, for
signatures, two members of the same class (one type's operations share a receiver).

```sh
python3 scripts/function_catalogue.py query 'bool (const Aabb3d&, const Aabb3d&)'
python3 scripts/function_catalogue.py change origin/main        # with both bodies
python3 scripts/function_catalogue.py change origin/main --body-lines 0
python3 scripts/function_catalogue.py groups
python3 scripts/function_catalogue.py list                      # one JSON object per function
```

Use it three ways:

1. **Before writing a function**, query its signature. This is "search before
   writing a helper" made quick.
2. **On a change**, `change BASE` lists only groups holding a function this branch added or edited since
   it left `BASE` (the merge base with `HEAD`, so a `BASE` that has moved on does not
   show other people's changes), counting uncommitted and untracked files. A diff
   that git reports but whose paths cannot be read is an error, and the scripts fix the
   diff prefixes so `diff.noprefix` and `diff.mnemonicPrefix` do not matter.
3. **At review**, answer for each listed group: the same mechanism, or why not. A pair
   judged intentionally alike goes in `scripts/function_catalogue_accepted.tsv` with
   its reason, and is not listed again.

It never fails a build. On `a6010346f` it finds `FindEither` identical in five
`engine/src/core/config/*Config.cpp` files, `FindZoneHeader` written again as
`FindHeader` in `DockRoute.cpp` and `FindZone` in `PartitionOutline.cpp` and
`ZoneGraph.cpp`, `BoundsOverlap` in `WorldLinkValidation.cpp` beside
`Aabb3d::Intersects`, and two `EntityKey` copies of `EntityIdHash` in
`BrushDrawSet.cpp` and `SelectionRenderer.cpp`.

It cannot see two mechanisms that share no signature, shape or calls, a copy written
inline inside another function, or a lambda. Those stay a reviewer's question.

### Proof against the 2026-12-11 audit

During brush subtract the owner found a set of duplicates by hand: `Overlap` copying
`Aabb3d::Intersects`, `EntityKey` duplicating `EntityIdHash`, a hand-rolled position
hash, `Near` against `Vec3d::SqrDistance`, `MintedIndex` against `PointPool3D`, a
brush record lookup written in five places, `FaceArea` against the Newell normal
(with a third copy in `BrushLightmapCharts.cpp`), float and double casts, and three
stacked status enums.

The ones written that day were fixed before the work was committed, so none of them
is in `main`'s history. They were rebuilt for this proof: the eight new files as the
session wrote them, plus its `MintedIndex` edit, laid over `49302c820^` and run with
`change HEAD`. It lists 13 groups for 36 changed functions:

| Duplicate | Listed | With |
|---|---|---|
| `Overlap` | yes | signature: `Aabb3d::Intersects`; identical shape: `BoundsOverlap` |
| `EntityKey` | yes | signature: `EntityIdHash::operator()` and four other `EntityKey` copies |
| `Near` | yes, not with `Vec3d::SqrDistance` | signature: `NearlyEqual`, `NearlyCoincident` |
| `MintedIndex` | yes | near shape: `PointPool3D::Intern`, `PointPool::Intern` |
| record lookup | one copy | calls: `RecordRevision` with `RecordOf` in `SpaceWalls.cpp` |
| `FaceArea` | no | a cross product sum, written unlike the Newell loop: no shared signature, shape or calls |
| position hash | no | a lambda inside `SubtractFromBrush` |
| float and double casts | no | inline casts; `ToDouble` and `ToFloat` had no twin |
| stacked status enums | no | enums, not functions |

It also listed an `InsertOnCollinearEdges` copied from `BrushOps.cpp`, which the
audit had moved as well. The other record lookups are expressions inside larger
functions. The stacked enums are a special-case question: on the committed
`49302c820` the special-case report lists `SolidBooleanStatus` switched on in two
places.

The older copies the audit removed are in history. `change` run on the commit that
added each, against its parent:

| Copy | Commit | Changed functions | Groups listed | Listed with |
|---|---|---|---|---|
| `EntityKey`, `BrushPlacementFacts.cpp` | `9bfdc6904` | 364 | 59 | `EntityIdHash::operator()` and two `EntityKey` copies |
| `EntityKey`, `VolumeEvaluations.cpp` | `6140f3334` | 31 | 6 | the same, and the third copy |
| `WorldNewell`, `BrushLightmapCharts.cpp` | `5a856ea7f` | 42 | 10 | near shape: `BrushComputeFaceNormal`, `WorldFaceAreaNormal` |
| `WorldFaceAreaNormal`, then `MaterialPanel.cpp` | `847789bc0` | 248 | 63 | near shape: `WorldFaceNormal`; not `BrushComputeFaceNormal` |
| `PathNewellNormal`, `BrushOps.cpp` | `fd34cc2d7` | 211 | 55 | signature: `WorldFaceAreaNormal`; not `BrushComputeFaceNormal` (it takes a mesh and a face) |
| `NearlyEqual`, `BrushOps.cpp` | `b49ca80b3` | 29 | 7 | signature: `NearlyCoincident` |
| `PointPool3D::Intern`, `BrushOps.cpp` | `5eca2deb9` | 22 | 4 | identical shape: `PointPool::Intern` |

The committed brush subtract change itself, `49302c820` against its parent, lists
72 groups for 346 changed functions. A change that size is read with
`--body-lines 0` first.

Of the nine audit items the catalogue lists five, and it lists each of the seven
older copies with at least one twin. What it misses is code with no function of its own or
a mechanism written in a different form. Parsing with Clang would not change those
misses, so the catalogue stays on plain text.
