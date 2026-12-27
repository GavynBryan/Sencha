# Recordings of play

A recording says what ran in a play session and what each thing did, tick by tick, in
one file that another program can read. Kairo plays one back on a graph's map
(`docs/editor/kairo-workspace.md`), and the animation sheet lists what a rig decided.
Nothing in a game reads one.

It holds what happened and not the World: no positions, no component values. So it is
small, and it cannot be run again.

## Making one

| Console | |
|---|---|
| `recording.start [file]` | Records from here on, starting with what the histories still hold. Without a file it goes into the game's own folder, `recordings` beside its logs, where the ten newest are kept |
| `recording.stop` | Ends it. So do another `recording.start` and closing the game |
| `recording.save <file>` | Writes what the histories hold at this moment, for when something has just gone wrong and nothing was recording |

Kyusu records every play session it starts (`editor.pie.record`), under
`kyusu/recordings/<project>` in the log folder, and keeps the ten newest of each level, or of
each zone a world is played from. Of a session with a host and clients it records the host, which is where graphs run.

`PlayRecorder` (`engine/include/app/PlayRecorder.h`) writes at the end of each frame
and flushes, so a game that crashes leaves all but its last frame, and a reader can
follow one still being played. It ends as the systems close, before the level goes.

`+recording.start <file>` on a command line is read before there is anything to record, and
is run once the systems are there, before the first tick. That is how Kyusu asks for one. It
comes first on the line: a word after a command is that command's.

## Who writes into one

A *source* is something that keeps a history of what it did. It registers itself on the
World (`PlayRecordingSourcesOf(world).Set`), and a recorder knows none by name.

| Kind of lane | Its history | Where |
|---|---|---|
| `logic.graph` | `LogicGraphSystem`'s last 4,096 records | `logic/graph/LogicGraphRecording.h` |
| `ability` | `AbilityTrace` | `abilities/AbilityTraceWords.h` |
| `animation.rig` | The decisions of each rig that is traced (`anim.trace`) | `anim/AnimDecisionRecording.h` |

A rehearsal in Kairo is recorded in memory by the same writer, with a lane of kind
`logic.rehearsal` for what the person did, and one of kind `logic.rehearsal.verb` for each verb the graphs asked for,
which has it as `of` and what it was given as `given`.

To add one: keep the history in a `BoundedRing`, and register a function that visits what
is new with `BoundedRing::ForEachSince(writer.SeenOf(name), …)`, opens a lane for each
thing that ran with `writer.Lane(key, describe)`, adds a `PlayRecord` for each thing it
did, and passes what `ForEachSince` answers to `writer.AddLost`. A rig's log is part of its
component and so a ring of its own, which counts the same. Nothing else changes. A
kind's own members go in `PlayRecord::More`, which a reader of another kind passes over.

`recording/` includes `core/` and the ECS `World` and nothing else, so that logic,
abilities and animation can each write into it without knowing of each other.

## The file

`.playrec` is one JSON object to a line. The first says what it is:

```
{"type":"play.recording","version":1,"tick_seconds":0.0166}
{"lane":0,"kind":"logic.graph","entity":"Gate","asset":"asset://graphs/gate.sdata"}
{"in":0,"tick":120,"did":"entered_state","at":"$.data.states{fight}","says":"entered state fight"}
{"lost":12,"kind":"logic.graph"}
{"reached":480}
{"cut_short":"it had grown to 64 MB (recording.max_mb)"}
```

- A **lane** is one thing that one entity ran, and comes before anything it did. `label`
  tells it from others with the same entity and asset. `within` is the lane it was run
  from and `within_at` what of that one's asset ran it.
- A **record** is one thing a lane did. `did` is a word of its kind's, for programs;
  `says` is for people. `at` is what of the asset did it: for a graph the key Kairo's map
  uses, with `#` and the outlet for the way that was taken; for an ability its element's
  key. Any other member is its kind's own. A lane's ticks never go back: on a client, whose
  clock may be put back, one is written as of the tick its lane had come to.
- **`lost`** counts what happened and was gone from a history before it could be written:
  before the recording began, or more in one frame than the history keeps.
- **`reached`** says how far time has come, once a second and as the recording ends.
- **`cut_short`** is why a recording ends before play did.

A line not yet whole is left for later. A member of a record that is not known is kept and
shown with it, and one of anything else is passed over. A line that is not known is passed
over and counted, never refused; another `version` is refused. So is a record of a tick
before the last of its lane.

A key is written, and not a place in the compiled graph, so a recording still opens after
the graph was edited. What it names that is not there any more is counted as *changed
since*.

## Limits

| Limit | Past it |
|---|---|
| `recording.max_mb`, 64 | The recording stops, with a `cut_short` line, and the log says so once. Play goes on. It may be a line over |
| What a history holds: 4,096 for graphs, 512 for abilities, 64 for each rig | More than that in one frame, or before a recording begins, is counted as `lost`, never silently missing |
| Ten recordings for each game, and for each level or zone in Kyusu | The oldest is deleted when an eleventh begins |
| Two million lanes and records read of one recording, some 600 MB | The rest is not read, and it is shown as cut short there |
| A line of 1 MB | It is passed over and counted |
| JSON nested 256 deep, in any file | It is refused: a line of a recording is then passed over and counted |
| A file that cannot be written | The recording stops, and the log says so once |

A frame costs one visit to each source while recording and nothing otherwise. Kairo reads
at most 4 MB of a file in a frame; the animation sheet reads a whole one when it is opened.
