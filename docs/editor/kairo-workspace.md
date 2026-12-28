# The Kairo workspace

Kyusu's workspace for logic graphs (`editor/logic_editor/`). Designers know it as
**Kairo**: that is its tab's name and nothing else. It opens a `.sdata` of subtype
`logic.graph` (its row in `editor/kyusu/src/app/WorkspaceKinds.cpp`) and makes new
ones (`logic.new`). What a graph means when it runs is `docs/gameplay/logic-graphs.md`.

A graph is an ordinary data document in the session's `DataDocumentStore`. The Data
workspace and Kairo showing one file edit one document, and everything done here is a
step of the shared journal.

## What it shows

**The graph's states**, each a box that lists what it holds and what begins in it, with
an arrow for every way from one to another. An exit's arrow has its name, then when it is
taken as far as there is room; its card says it whole. A step that goes to a state has
a quieter one, named after the step.

**Inside a state**, its flows: each step is a box joined by a wire to the step after
it, with an outlet for every way on. A step reads as a sentence ("Hold *gate* shut"),
the same one the sheet and an ability say (`authored-api.md`, "Phrases"). What the
state holds and its exits stand beside the steps, with no wires, since they last as
long as it does.

A graph that needs no states has one, and opens inside it.

The same map draws both (`boxes-and-arrows.md`). The card is the selected element's own
rows, those of the Data workspace's sheet (`LogicGraphAuthoring`), or the state's, or
the whole graph's.

## What the hands do

| | On the states | Inside a state |
|---|---|---|
| Double click | Opens the state, or the one an arrow leads to | Opens the state an exit or a step goes to, or the graph a step runs |
| Drag a box | Puts it there | Puts it there |
| Drag from a box or an outlet to a box | An exit between the two | A wire |
| The same, let go on the ground | A new state with an exit to it | Asks which step goes there |
| Drag an arrow's end to another box | The exit, or the step that goes to a state, leads there | The wire leads there |
| The same, let go on the ground | Nothing | The wire is cut |
| Delete | Deletes what is selected | The same; what led to a step leads to the one after it |

Escape lets go of whatever is held, then of what is selected, then leaves the state.

Three explorers: **Graphs** (A) opens another, **States and Steps** (E) is the whole
graph as an outline, and **Add a Step** (O) lists every kind of step, verb and lease,
with what each does. A click adds one, and so does a double click. A step chosen there
goes where a wire was let go, or on the selected wire, or after the selected step and
before the one it led to, or on its own. Putting the list away forgets the wire.
Something chosen in another list is brought into view, after the map is framed again
for another state.

A box that was put somewhere says so in the document, as the element's `drawn_at`. The
rest are laid out, and so is always the box where the graph ends, which is nothing in the
document. Nothing that runs reads it. **Lay Out Again** lets the map place the selected ones, or
all that is shown when none is selected.

What is selected, and the state shown, stay the same ones through undo, redo, a rename
and an edit made elsewhere: they go by key, and by place only where a key is missing or
used twice. A selected wire of a list, such as one of several branches, is let go when
the list grows or shrinks. A new step or a copy is written last in its list, so that a
graph that inherits the others states nothing but it. The copy of an exit follows the
original, since exits are asked in order.

## What is wrong, and what may be

What stops a graph from running is written on the box it is about, counted on its state
and listed as a problem. Choosing the problem shows the box.

Advice is listed as information, for every open graph as its problems are, and stops
nothing. There is one kind: a flow that waits for an event it can miss. An event that
fires before the flow reaches its wait is gone, and the flow waits for the next. Where a
query would still answer for it, the box names the query to wait on instead, unless the
event is heard anywhere, since a query is asked of one thing. An event says which that is
where it is declared (`SENCHA_EVENT_ANSWERED_BY`, `authored-api.md`), so a game's own
events are advised on as the engine's are.

## What it did in play

Every play session Kyusu starts is recorded (`docs/gameplay/play-recordings.md`).
**Follow the Latest Play** (R) opens the newest recording, even while the game is still
running; **Recordings** (P) lists the others with each graph that ran in the open one, a
graph that another ran under it. **Open a Recording...** takes one from anywhere.

The clock at the bottom has the states the graph was in, and a mark where something
failed. The map shows the moment the clock is at:

- each box has one line: *Here since*, *Waiting for 1, 3* (which of a list), *Waiting to
  hold*, *Held*, *Failed at*, *Done 3 times* or *Not yet*. *Before* a time is for what stood
  so when the recording began or a save was loaded, and *Not known yet* is for the same at a moment earlier than that
- what has just happened is lit
- an arrow says how often it was taken, and one never taken is dim

Whoever looks inside the state the graph is in goes with it to the next one. The card
says what the selected part did, latest first, and **Go There** moves the clock to one of
those. **What Happened** (H) lists everything recorded, abilities and rigs included, and
can be filtered; choosing one goes to its moment, and to the part of the graph that did
it.

At the end of a recording the clock follows the game, into the level when it is loaded
again too. Moving it back stops that, until **Back to Live** (End). Space plays, comma and period go to the last and the next thing
that happened, and the square brackets change the speed.

A recording is of the graph as it was then. Editing the graph while one is open is
allowed: the parts that are still there keep their marks, and the card counts those that
are not. The card also says when something is missing from the recording, and why.

## Rehearsing

**Rehearse This Graph** (T) runs the open graph with no level, on the game's own graph
system. It shows in what order things happen and what stops what. It does not show whether
a fight feels right: nothing moves, and nobody plays.

The card has it above the graph's own settings, or below a part that is picked on the map. It says which
graph is rehearsed, since the one on show may be another.

Nothing the graph asks for is done. Each slot is filled by an entity that stands in for a
real one, under the slot's name, and a person takes the place of everything else:

- **Make Something Happen** lists the events the graph listens for now, each filled in as the
  graph wants it. **Do This** makes it happen in the next tick and runs one more, in which
  a graph takes up what it heard. **Do Together with the Last** is in the same tick as what
  was done before it. *Anything else* takes any other
  command: giving a tag, ending an entity. What the graph holds is there too, to
  **Finish** or **Fail** where the verb can do either.
- **Decide What It Is Told** lists what the graph asked. An answer is written first, and counts
  once **Answer This** is pressed. A question nobody has answered is *not known yet*, and is
  never guessed: a wait goes on, an *if* takes its other way. A verb
  is accepted until it is told to refuse, for one of its own reasons. **Decide Before It
  Asks** settles one for whatever it is given, which then shows on each question it goes for;
  a decision for one exact question comes before that.
- **Where It Stands** says what the graph waits for and lists all that was done to it, each of
  which can be undone.
- **Who Takes Part** has how many entities a slot is given, what each has, and the graph's settings.

Who stands in is somewhere, takes tags, and has the component its slot asks for. Under
*also has* it is given others, for the conditions that ask who has them. What the graph itself
does to an entity is stood in for like the rest: a tag it gives is not there afterwards, and
one it ends is still alive, until a person makes that so under *Anything else*.

The clock is the one for recordings, at the game's own tick rate. Space runs the rehearsal on, and full stop runs it to the
next thing that happens, looking up to a minute ahead. Moving the clock back looks at what
happened without running anything; **Go On from Here** then drops what came after. An edit
to the graph runs it all again, to where it was.

**Keep as a Test...** writes the rehearsal to `.rehearsals` in the project folder: what was
done, everything the graphs did, and each verb they asked for with what it was given. It asks before it takes the place of another. **Rehearsals** (K) lists those, and **Check Every
Rehearsal** opens that list, runs each again, with edits that are not saved, and says at which moment one first went
another way. So does
the command line, whose exit code is 1 when one failed:

```sh
kyusu_batch --project <project.senchaproj> --check-rehearsals
```

A kept rehearsal is JSON of type `logic.rehearsal`, version 1. It names graphs by their
identity, so a graph that is moved is found again, and keeps the tick rate it was made at. What a verb was
given is kept as a person reads it, an asset by its path: moving one that a verb is given is a difference. It is
never cooked. What a person did that came to nothing, such as a verb told to refuse for a reason it
no longer has, counts as something that happened, so a test whose own steps stop working fails.
A run whose recording is not whole is neither kept nor passed: nothing can be held against what is missing.

| Limit | | Past it |
|---|---|---|
| The length of a rehearsal | 36,000 ticks, 10 minutes at 60 a second | it goes no further, and the card says so |
| Entities that verbs make to answer with | 1,024 in a run | they answer with nobody, and the card says so |
| Questions, and verbs, that are listed | 128 of each | the card says there were more. What is decided for one whatever it is given goes for those too |

## How it is built

| Part | What it does |
|---|---|
| `LogicWorkbench` | The open graph, which part is shown, what is selected, and every edit as one step. It needs no window |
| `map/LogicGraphMap` | The graph as a `BoxMap` |
| `map/LogicMapKeys` | What each box and arrow is called: an element's path by keys, and its outlet; and which element one has become after a change |
| `map/LogicGraphMapEdits` | What a finished gesture does to the document's data |
| `logic/LogicGraphReadings` | Each open graph read once, with what is wrong with it and the advice on it, for the map and every sheet of it |
| `logic/LogicGraphAdvice` | The advice above |
| `logic/LogicGraphAuthoring` | A graph as a sheet, here and in the Data workspace |
| `LogicExplorers` | The explorers' lists |
| `replay/LogicPlayback` | What one graph of a recording had done by a tick. Going forward adds to it; going back starts it over |
| `replay/LogicReplay` | The open recording, which graph of it is shown, and the moment |
| `replay/LogicReplayMarks` | What that puts on the map |
| `replay/LogicReplayTimeline` | The clock's lanes and marks. What is closer than a 400th of its length is drawn as one |
| `replay/LogicReplayExplorers`, `LogicReplayProperties` | The two lists, and the card's section |
| `replay/LogicReplayDesk` | Those behind the workspace's actions. It needs no window |
| `rehearsal/RehearsalStage` | One run of a rehearsal: a World of stand-ins (`PreviewWorld`), the game's graph system, and a recorder |
| `rehearsal/RehearsedVerbs`, `RehearsedQueries` | What is behind every verb and query there |
| `rehearsal/RehearsalScript`, `LogicRehearsal` | What was done to the graph, and the clock that runs it. It is a `PlayRecordingFeed`, so the replay shows it as it shows a game's |
| `rehearsal/RehearsalOverviewSection`, `RehearsalHappeningsSection`, `RehearsalDecisionsSection`, `RehearsalProgressSection`, `RehearsalCastSection` | The card's sections, in their order |
| `rehearsal/KeptRehearsal`, `RehearsalCheck` | A rehearsal as a file, and whether it still goes that way |
| `rehearsal/LogicRehearsalDesk` | Those behind the workspace's actions. It needs no window |
| `KairoWorkspace` | Those on a window |

The ways on from a step are read from what its kind declares
(`editor/common/src/logic/LogicOutlets`), so a new kind of step has its outlets here
without a change (`logic-graphs.md`, "Adding a kind of step"). The map is built again
only when the document, the project's names, the part shown or the selection changes.
