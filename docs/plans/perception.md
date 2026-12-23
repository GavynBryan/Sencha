# Perception v1

Date: 2026-10-14. Status: stages A-F built. Scope: sight,
the observation contract, diagnostics with world drawing, and the authored read
path. Hearing shapes the contract but is not built here.

Perception answers one question: what can this entity acquire from the world
right now? It does not remember, believe, judge hostility, or pick behavior.
Sensors detect, observations communicate, memory retains, cognition
interprets, and no entity has to take part in every stage.

## Ownership

| Piece | Owner | Layer |
| --- | --- | --- |
| Range, cone, ray (`TestSight`, `TestSightGeometry`) | `spatial/sight/SightTest` | spatial |
| Where an eye is and what it reaches (`SightSensor`, `SightTarget`) | `spatial/sight/SightComponents` | spatial |
| Eye and sample point in the world (`PlaceSightObserver`, `PlaceSightTarget`) | `spatial/sight/SightPlacement` | spatial |
| One tick's evidence (`Observation`, `PerceptionFrame`) | `perception/` | gameplay substrate |
| Running the senses each fixed tick (`PerceptionSystem`) | `perception/` | gameplay substrate |
| Authored questions about the frame (`perception.*` queries) | `perception/PerceptionQueries` | gameplay substrate |
| What an observer retains (`ObservationMemory`, `ObservationMemorySystem`) | `perception/` | gameplay substrate |
| Ears, staged stimuli and the hearing pass (`HearingSensor`, `PerceptionStimuli`, `HearingScan`) | `perception/` | gameplay substrate |
| Lines a simulation system wants shown (`DebugLineChannels`) | `debug/DebugLines` | neutral, no render |
| Lines in render form, the pass, the feature | `render/debug`, `graphics/vulkan/DebugLinePass`, `render/feature/DebugLineRenderFeature` | render |

The sight components live beside the sight test, not in `perception/`,
because candidate evaluation reads them too. An entity's authored eye is one
fact with two readers. The `visibility` and `route_visibility` measures use an
observer's `SightSensor` and a target's `SightTarget` when the entity has
them. Their `eye_height`, `target_height`, `half_angle_degrees` and `range`
arguments only describe eyes that have no entity behind them, such as grid
points.

## Components

`SightSensor { Range, HalfAngle, EyeOffset, LooksFor }`. The half-angle is stored in
radians and authored in degrees. The eye faces the entity's world forward axis
(-Z). A sensor is usable when the range is positive and finite, the half-angle
is in (0, pi], and the offset is finite. An unusable sensor is counted in the
diagnostics and sees nothing.

`SightSensor::LooksFor` is an optional gameplay tag. When set, the scan drops
every target not carrying it or a tag beneath it before range, cone and ray,
so those targets are not candidates and spend none of the observer's ray
budget; a target without tags carries none. Unset, the sensor looks for every
target. The filter belongs to the observer because what matters depends on
who is looking; candidate measures, which ask whether a point is in view, do
not read it.

`SightTarget { SampleOffset }`. A target needs a `WorldTransform` and nothing
else: no sensor and no body. An observer never sees itself.

Both are plain values, so removing either removes the capability on the next
scan. Neither implies hostility, importance, memory, or any AI component.

## Observation contract

```
Observation { Observer, Sense (GameplayTagId), Subject, Position, Tick, Confidence, Kind (GameplayTagId) }
```

- `Subject` may be invalid for an anonymous stimulus (hearing).
- `Position` is where the subject was observed, captured at scan time.
  Consumers do not resolve `Subject` to a current transform and call that the
  observed position.
- `Confidence` is in [0, 1]. Sight reports 1. Hearing reports how near the sound
  was: 1 at its source, 0 at the edge of its reach.
- Sense ids are gameplay tags (`perception.sense.sight`). Observations are
  never serialized, so registration-order tag ids are safe here.
- `Kind` says what was heard. Sight leaves it empty.

`PerceptionFrame` is a World resource holding the current tick's
observations. Rows are grouped by observer and sense in ascending `EntityId`
order, so the result does not depend on chunk layout. Spans into it are valid
until the next tick's `Begin`; anything kept longer is copied out.

Coverage is per observer and sense: `Complete`, `Partial` (the work cap
stopped the scan) or `NotEvaluated` (no row for that pair). A missing
observation proves absence only when coverage is `Complete`.

## Scheduling and freshness

Each fixed tick runs FixedLogic, then the event drain, then Physics, then
transform propagation, then PostFixed. `PerceptionSystem` runs in FixedLogic,
so at tick N it reads `WorldTransform` and the physics broadphase as tick N-1
left them. The frame is stamped N, and it describes that completed snapshot.
Anything that reads observations in FixedLogic, or moves bodies in the physics
world directly, declares `After<X, PerceptionSystem>`.

The frame lives within one tick, so zone residency, which runs before ticks,
can never leave stale rows readable as current evidence. Events drained after
FixedLogic N become stimuli that perception reads at N+1. That fixes the
hearing tick without any same-tick ordering question.

A game opts in with `RegisterPerception(schedule, console)` after
`RegisterPhysics`; the FPS template does. Sight needs physics; without it there is no occlusion
answer, so registration asserts physics is present. A game that never
registers perception runs no perception work. A registered system with no
sensors finds an empty observer list and stops.

Only the authority senses (`IsSimulationAuthority`). A client's frame stays
empty, which reads as `NotEvaluated` everywhere and never as absence.

## Work limits

Range and cone are rejected before any ray. Rays are capped per observer
(`perception.sight.rays_per_observer`). A shared cap walked in id order would
starve the same high-id observers on every tick, permanently. A per-observer
cap needs no multi-tick scheduler. An observer that hits its cap is `Partial`,
and the candidates it never tested produce no observation.

An observer scans once every `perception.sight.scan_interval_ticks`, staggered
by id, with the first scan immediate. Between scans its last observations stand
in the frame with their original tick and coverage, minus any subject that has
since been destroyed, so queries still answer rather than reporting nothing.
`ObservationMemorySystem` only takes observations of the current tick. Rays are
about 80% of perception at 256 enemies and all-pairs geometry about 6%, so the
interval, not an index over targets, is what bounds the cost.

Targets are gathered once per tick from the logic partitions and sorted by
id. Scratch storage is retained, so a steady state does not allocate. A
spatial index is not built until a measured encounter exceeds the ~1 ms gate.

## Authored read path

Engine-declared queries, installed with the rest of the engine's vocabulary so
editors validate them without a running game:

| Query | Arguments | Result |
| --- | --- | --- |
| `perception.sees` | observer, subject | bool |
| `perception.sees_tagged` | observer, tag | bool |
| `perception.nearest_seen_tagged` | observer, tag | entity |

They answer for sight alone: another sense's observations and coverage never
change them, and queries spanning senses will be separate names. "Seen"
answers true. It answers false only when the observer's sight scan this tick
is `Complete`. A partial or missing scan answers `Unavailable`,
which the authored contract already defines as "does not apply here", never
false. `nearest_seen_tagged` answers `Unavailable` when nothing matching was
seen. "Tagged" matches the subject's `GameplayTagContainer` hierarchically.
The queries are bound to the World's `PerceptionFrame`, which exists whether
or not a game registered perception. A game without perception therefore gets
`Unavailable`, not an unanswered query.

Candidate evaluation reaches the same answers through its `authored_query`
measure. That makes "of the things I can see, pick one" a definition, not
code.

## Hearing

`HearingSensor { Sensitivity, EarOffset }` is an ear. A `PerceptionStimulus
{ Source, Position, Radius, Only, Kind }` is something to hear, staged on the
authority with `StagePerceptionStimulus` or, from content, the
`perception.stimulus` verb (`{source?, position?, radius, only?, kind?}`; without a
position it happens where the source stands). The hearing pass runs after
sight in `PerceptionSystem`, takes every stimulus staged since the last pass,
and reports into the same frame under `perception.sense.hearing`:

- `Radius` is how far it carries in the open. An ear hears it when it *seems* no farther off than
  `Radius × Sensitivity`, with confidence falling from 1 at the source to 0 at that reach. See "What is in the way".
- A stimulus with `Only` reaches that observer alone, wherever it is, at
  confidence 1: being struck is heard by what was struck.
- A source never hears itself. The observation's subject is the source, which
  may be invalid for an anonymous sound.
- `Kind` is a gameplay tag saying what was heard, and the observation carries it.
  The engine registers none. Match it with `GameplayTagRegistry::IsDescendantOf`,
  so an observer that answers `sound.gunshot` answers `sound.gunshot.rifle`.

What a kind means is the listener's: the game decides which kinds alarm which
characters. It reads them from the tick's `PerceptionFrame`, where two sounds from
one source are two observations. `ObservationMemory` does not record kinds, and a later
sound from the same source overwrites its entry. An ally told of the sound
through `ObservationSharing` learns where it was and not what it was.

A stimulus staged before a tick's pass is heard that tick, after it the next,
and each is heard once.

### What is in the way

A sound seems twice as far off for every 6 dB that walls, turns, shut doors and acoustic edges take from it. The pass
asks `AcousticQuery` for that, as the player's ears do ([acoustic-query.md](../audio/acoustic-query.md)), so what a
character hears and what the player hears come from the same walls. Of the ways a sound arrives, the loudest counts. In
the open nothing is taken, and a radius means what it says.

- Through a world link a sound can seem nearer than it stands.
- The position an observation carries is where the sound was made, not the doorway it came by.
- Where no attached zone was cooked with acoustics, distance is all that counts.
- A stimulus with `Only` asks nothing.

| A tick's limit (`HearingStats`) | Value | Past it |
| --- | --- | --- |
| Stimuli whose ways are looked for | 8 | straight-line distance, as if nothing were in the way |
| Questions, one for each ear a stimulus could reach in the open | 128 | the same |

Both go to the loudest stimuli first, and of one stimulus's ears those of the lowest entities. An ear whose question was left out has a `Partial` hearing scan that tick, and every
other a `Complete` one. The debug panel shows both counts and how many were left out (`Unasked`). A sound nobody could reach in the
open takes nothing of either.

Timed by hand, optimised, on one machine that was also building: a question takes about 0.02 ms, so 128 of them 2.5 ms.
Looking for the ways goes only as far as the sound carries. In a grid of 6 m rooms with a doorway in every wall that is
0.03 ms for a sound that carries 15 m, 0.5 ms for 40 m and 1.3 ms for 60 m; with rooms of 2 m it is 0.7 ms for 15 m and
4 ms from 40 m on. So eight loud sounds in one tick take 4 ms at 40 m in rooms
of 6 m, and 32 ms where every room for 40 m round is 2 m across.

- A sound that reaches more than 1024 rooms, or carries more than 150 m, goes round corners only as far as that. Past it
  an ear hears it through the walls alone, and its scan is `Complete`.
- A second sound within half a metre of the last with the same reach looks for nothing again. Its ways are those found
  from the first one's place, measured from its own.

## Memory

`ObservationMemory { RetainSeconds }` on an observer keeps up to eight
entries, one per subject: the last observed position, a velocity measured
from two observations at most 0.25 s apart, the sense and confidence, `Age`
(seconds since last observed), `Tracked` (seconds observed without a
lapse) and `Facing`, the way the subject faced when it was observed. An
anonymous observation refreshes the remembered anonymous entry
within 2 m of it, or starts one. A full memory replaces its oldest entry,
except that subjects carrying its `Prefer` tag, or one beneath it, are
replaced last and never for a subject without it, and an entry older than
`RetainSeconds` is dropped. A squad that can see eight of its own members
still remembers its enemy.

`ObservationMemorySystem` runs in FixedLogic after `PerceptionSystem`, on the
authority, over the logic partitions; `RegisterPerception` registers both. It
copies out of the frame, so nothing it keeps outlives a tick's spans. Memory
never interprets an entry: what counts as a threat is the reader's question.

Queries, from the observer's memory:

| Query | Arguments | Result |
| --- | --- | --- |
| `perception.remembers` | observer, subject | bool |
| `perception.last_seen_position` | observer, subject | vector |
| `perception.last_seen_velocity` | observer, subject | vector |
| `perception.seconds_since_seen` | observer, subject | float |
| `perception.seconds_tracked` | observer, subject | float |
| `perception.nearest_remembered_tagged` | observer, tag | entity |

### Sharing

`ObservationSharing { group, radius, delay_seconds }` puts an observer in a
group named by a gameplay tag. Each observation a member makes reaches every
other member's memory after `delay_seconds`, if that member stands within
`radius` of the one that made it (zero reaches all), under the
`perception.sense.shared` sense and with the subject's facing as observed.
Sightings of the group's own members are not passed on: the group already
knows where its members are. A member's own sight in the same tick is never
overwritten by what it is told, so a reader that asks whether a subject is in view still checks for
sight. Only members in the tick's thinking partitions (`FixedLogicContext::Partitions`,
which hold the persistent partition) send or receive; a member in a zone that
does not think is told nothing, just as its memory neither ages nor forgets
there. Sightings of a member are kept back wherever it stands. Members are visited in
entity order, so sharing is deterministic. A
squad's radio is a radius and half a second; a hive is zero and zero.

They answer `Unavailable` off the authority or for an observer with no
memory. A subject never remembered answers false for `remembers` and
`Unavailable` for the rest. `nearest_remembered_tagged` skips subjects no
longer alive. A remembered position is where the subject was; a reader that
wants where it is now asks `perception.sees` first.

## Diagnostics

`PerceptionStats` per tick: sensors, unusable sensors, candidates, rejected
by range, rejected by cone, blocked, seen, rays, partial scans.

World drawing goes through a general debug-line path that any simulation
system can feed:

1. A producer owns a named channel in the `DebugLineChannels` World resource.
   It clears and refills the channel when it has new state. Channels persist
   across frames, so a frame that runs no tick still shows the last tick, and
   a catch-up burst shows its final tick.
2. `DefaultRenderPipeline::ExtractRender` copies enabled channels into a
   render-domain `DebugLineFrame` (`debug.draw`, off by default).
3. `DebugLineRenderFeature` (MainColor, after meshes) records
   `DebugLinePass`. Depth-tested lines are drawn first, then on-top lines,
   both from per-frame scratch. The backend reads only the extracted frame.

The debug-line path is described in `docs/renderer/features-and-passes.md`
(`DebugLineRenderFeature`).

Perception's channel (`perception.debug.draw`) shows each sensor's eye,
facing and cone. For the observer selected in the Perception debug panel it
also draws a green line to each seen sample, a red line to each blocking hit
with the occluded remainder dimmed, and a marker at each observed position.
The Perception panel in the debug overlay lists the counters and every
observer with its coverage, and for the selected observer each candidate's
outcome and its memory. That is enough to explain why any target was or was not seen.

## Lifecycle and networking

- Observations only name entities alive at scan time, and the frame is
  rebuilt every tick.
- Removing a sensor or target, destroying an entity, or unloading its zone
  takes effect on the next scan.
- `PerceptionFrame` is not replicated. Decisions made on observations reach
  peers through movement, AbilityKit and replication, as any authoritative
  decision does.
- Durable memory, when it exists, keys on `PersistentEntityId` and stable
  vocabulary, never on runtime ids.

## Stages

A. Built. Sight primitives (from eqs-core), `EntityId` ordering, sight
   components and placement; candidate measures read the components.
B. Built. Observation runtime: `Observation`, `PerceptionFrame`,
   `PerceptionSystem`, `RegisterPerception`, sense tag, work cap, stats.
C. Built. Authored queries, declared through `InstallEngineVocabulary` and
   bound by the engine.
D. Built. Debug lines (channels, extraction, pass, feature) on the
   colored-vertex pipeline the editor shares, perception drawing, and the
   Perception panel.
E. Built. Hearing: `HearingSensor`, staged stimuli and `perception.stimulus`,
   observations through the same frame.
F. Built. Memory: `ObservationMemory`, `ObservationMemorySystem` and the
   memory queries.

## Not in v1

Appraisal, belief, alertness, behavior selection, communication,
prediction, multiple sample points, lighting-aware concealment, sound
occlusion and propagation, parallel or multi-tick scanning, a sense registration framework,
and a spatial index. Each waits for a real consumer or a measurement. None is
excluded by the contract.
