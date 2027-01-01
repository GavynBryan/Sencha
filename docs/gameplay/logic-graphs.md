# Logic graphs

A logic graph is authored logic that takes time: an encounter, a puzzle, a lift,
a storm. It is a `logic.graph` data asset made of **states**. While a state
lasts it holds what it says it holds, and its **flows** run: steps joined by
wires, which wait and go on. What answers at once and is then over is a response
(`docs/gameplay/responses.md`), and its commands are the simplest graph.

| Mechanism | Owns | Knows nothing of |
|---|---|---|
| `LogicStepKind` (`logic/steps/LogicStepKind.h`) | everything one kind of step is: its members, how it is read, compiled and run | the other kinds, and who runs it |
| `ReadLogicSteps`, `ReadLogicCommands` (`logic/steps/LogicStepReader.h`) | the two spellings of "which step comes after which": keys in a graph, order in a response | any World |
| `LogicStepCompiler` (`logic/steps/LogicStepCompiler.h`) | putting steps in one flat table, and what each may read | states and slots |
| `RunLogicFlow` (`logic/steps/LogicStepRun.h`) | running steps until the flow ends, or comes to one that needs its flow kept | how a flow is kept |
| `LogicGraphDesc` (`logic/graph/LogicGraphDesc.h`) | the asset as content says it | any World |
| `MeasureLogicGraph` (`logic/graph/LogicGraphShape.h`) | that every step is reached, that no loop runs without waiting, and how much a graph can need | what a step does |
| `CompileLogicGraph` (`logic/graph/LogicGraphCompiler.h`) | one World's table for a graph, with the graphs it runs unfolded into it | files |
| `LogicGraphStore` (`logic/graph/LogicGraphStore.h`) | one compile for each graph and settings in use, and doing it again when the words or the data change | who runs it |
| `TickLogicGraph` (`logic/graph/LogicGraphRunner.h`) | one tick of one running graph, on a `LogicGraphRun` | the other graphs |
| `LogicGraphSystem` (`logic/graph/LogicGraphSystem.h`) | every running graph in a World: their order, their events, the limits on a tick, the history | what a step does |

## The asset

```json
{
  "label": "Lock-in",
  "parameters": [{ "key": "settle", "default": 1.5 }],
  "slots": [{ "key": "volume", "component": "sencha.physics.collider" }, { "key": "places", "most": 6 }],
  "variables": [{ "key": "who", "type": "entity" }],
  "start": "waiting",
  "states": [
    { "key": "waiting",
      "exits": [{ "key": "entered", "on_event": "sensor.enter", "at": { "slot": "volume" }, "to": "fighting" }] },
    { "key": "fighting",
      "holds": [{ "key": "music", "hold": "audio.music", "arguments": { "track": { "data": "asset://music/fight.sdata" } } }],
      "steps": [
        { "key": "start", "on_enter": true, "next": "settle" },
        { "key": "settle", "wait": { "param": "settle" }, "next": "end" },
        { "key": "end", "end": true } ] } ]
}
```

- **`slots`** are entities whoever places the graph gives it. `most` makes one a
  list of up to 16. `component` is the identity of one, as `has` names it: the editor's
  picker offers only what has it, and what fills the slot is not checked when the
  graph runs. A slot is needed unless it is `optional`.
- **`variables`** are what a running graph keeps under a name, across states.
  `type` is `number`, `integer`, `bool`, `string`, `choice` (which lists its
  `choices`), `tag`, `entity`, `vector`, `asset` or `data` (which say what `of`).
  `starts` is read as the graph starts, from its entity and its slots and nothing else. Without
  it the variable has no value until it is set.
- **`parameters`** are settings, as an ability has them: `{"param": "settle"}`
  wherever a number stands is filled in before the graph is read. One that stands
  for a tag or an asset needs a `default_text`: a graph is read with its defaults
  as it loads.
- **`start`** is the state it begins in; the first one when left out.
- A state's **`exits`** lead `to` another state, or are the `end`. One is taken
  when its `on_event` is heard and its `when` holds, or, with no event, once
  its `when` holds. An empty list of
  conditions holds: an exit's or an option's `when`, an `if`, a response's
  `conditions`. A `wait_until`, an `all` and an `any` may not be empty.
- A state's **`holds`** last exactly as long as it does.
- **`drawn_at`**, on a state, a step, a hold or an exit, is where the editor's map
  draws it, `[x, y]`. Running reads nothing of it.

Reading checks each step's form, its wires and the limits, and reports every
problem with the way to it: `fighting/settle: leads to 'nowhere', which the state
does not have`. Compiling for a World checks what a step names: a slot, a
variable, a result, a verb, an event, a tag.

## Steps

One member says what a step is. `next` is the step after it, and left out, the
flow ends there. Any other exit left out leads where `next` does, but for two: the
`unknown` of an `if` leads where its `else` does, and a `wait_hold` with no `failed`
goes on waiting for a hold that failed. A step that ends its flow has no `next`.

| Member | Does | Other members |
|---|---|---|
| `on_enter`: true | begins a flow as the state starts | |
| `on_event`: event | begins one when the event happens | `at` or `anywhere`, `with`, `when`, `as`, `if_running` |
| `on_signal`: tag | begins one when this entity's graph is signalled | `as`, `if_running` |
| `verb`: name | does it now | `arguments`, `as`, `on_failure`, `on_refused` |
| `set`: variable | gives it the value of `to` | `to` |
| `signal`: tag | signals the graph of the entity `at` | `at` |
| `announce`: event | says that it happened, at this entity or `at` another | `at`, `with` |
| `hold`: name | keeps a lease until the state ends | `arguments`, `until`, exit `failed` |
| `if`: conditions | goes one way or another | exits `then`, `else`, `unknown` |
| `choose`: order | takes one of its `options` | `options`, exit `none` |
| `wait`: seconds | waits; `{"between": [2, 9]}` draws the time | |
| `wait_for`: event | waits until the event happens | `at` or `anywhere`, `with`, `when`, `as` |
| `wait_until`: conditions | waits until they hold | |
| `wait_hold`: step | waits until what that step holds has completed | exit `failed` |
| `all_of`: steps | starts them all, and goes on once every one has ended | |
| `first_of`: branches | starts them all, and goes on once one has ended; the others are cancelled | each branch `do`, exit `then` |
| `for_each`: list slot | starts the step `do` for each entity in it | `as`, `in_turn`, `do` |
| `graph`: `{"data"}` | runs another graph whole | `slots`, `parameters` |
| `go_to`: state | ends this state and starts that one | |
| `end`: true | ends the graph | |

A wait never passes in the tick it is reached, even when what it waits for is
already so. That is what lets "every loop has a wait on the way round" promise
that a graph cannot hang. A state's exits are first tried in the tick after it is
entered, for the same reason.

**Choosing.** `first` takes the first option whose `when` holds, `in_order` each
in turn, `random` draws by `weight`, and `shuffled` draws so that each comes once
before any comes again. Draws are a function of the running graph's seed and how
many came before, so they are the same on a replay.

**When a condition cannot be told yet**, such as whether something is inside a
volume in the tick after a load, `if` goes the way of `unknown`, and without one
the way of `else`.

**What a step may read** is `{"slot"}`, `{"variable"}`, `{"port": "self"}` and
`{"result"}`: what an earlier step answered, or the payload of the event it
heard, under the name it gave in `as`. "Earlier" means that the wires can lead
from that step to this one. Values and conditions are the authored API's
(`docs/gameplay/authored-api.md`, "Values and conditions").

**A branch** goes on only through the step that joins it: no wire leads from one
branch into another, or out of one.

## A graph inside another

`graph` runs another graph whole and goes on when it ends. Its slots take values
read as the step is reached. A list may be given to a slot that takes at least as
many. `parameters` are its settings for this use alone. Compiling unfolds it into
the outer graph's table, with variables and answers of its own, under the way to
it: `waves/near/arriving/spawn`. A graph that would run itself, however far
down, is refused.

One `graph` step runs its graph once at a time. Two starts may lead to it: a flow
that comes to it before the graph has ended ends there, and the history says so.

## Running

An entity runs a graph through its `LogicGraph` component: the asset, and the
settings this placement gives. Its slots are filled from the entity's
`EntitySlots` (`docs/gameplay/entity-slots.md`), and filled again when those
change. A needed slot that is not given, or one given more than it takes, is
logged, and the graph runs all the same.

- **On the authority only.** Another machine runs none and only follows them ("On
  other machines"). It lets go of what it held if it stops being the authority.
- **Once each fixed tick**, after the responses and before anything moves, so what
  a graph starts acts in the tick it is started.
- **In order of persistent identity**, then those with none in entity order. Two
  graphs that only tell each other things end the same whichever is first: an
  event announced in one tick is heard in the next. What a verb changes at once,
  such as a counter, a graph that runs later sees in the same tick.
- **While its zone is awake.** One that sleeps hears nothing, keeps what it holds
  and does not run its waits down.
- **Entities are kept by identity**, so that a graph can tell one whose zone is
  not loaded from one that has ended, and find it again when it comes back.

A graph whose asset is edited, or which names data that is, goes on where it was
("Remembering"). An edit that does not compile is reported, and the last one that did goes on.

A flow whose verb ends the graph's own entity runs its other steps up to the next
that waits, as a response's commands do. Nothing of the graph runs after that, and
what it held is let go.

## One tick

Graphs run one after another on the simulation thread, since a verb changes the world
as it is called. For each:

1. Slots are filled again if they changed. A graph that has not started enters its
   first state.
2. Each running part tests its exits in the order they are listed, and takes the
   first that is open. An outer graph comes before the graphs in it. When none is
   open, a `go_to` put off in the last tick is taken.
3. What is held is looked at: what waits is tried again, and what has completed,
   failed or lost what it was on is noticed.
4. Flows that are ready run, in the order they began.
5. Events are acted on one at a time. Each wakes the flows that wait for it,
   begins those it starts, and is followed to its end before the next: a flow that
   counts presses counts two in one tick.
6. The other waits are asked, in the order their flows began. Each that is over
   goes on before the next is asked, so a later one sees what an earlier one did.

A part changes its state once a tick at most. A second `go_to` waits for the next.
An exit hears what happens from the tick its state is entered in, and nothing from
before it. Within that tick it does not matter which came first, since another
graph may run before this one or after. A flow that comes to
`wait_for` because of one event hears the ones after it in the same tick.

As a state is entered, the flows of the last one are cancelled and let go of what
they hold, then the two states' holds are compared, and then the new one's flows
begin. What a step of a state answered is forgotten when it is entered again;
variables are kept.

## Holding

A hold is a lease (`docs/gameplay/authored-api.md`) under a key of the
graph's, so that letting go of one never touches another. It stands one of four
ways:

| | |
|---|---|
| waiting | what it is on is not loaded, or cannot be told yet: tried again each tick |
| held | |
| completed | its provider says it is done. It is still held |
| failed | it was refused, or what it was on has ended |

Two states that hold the same verb with the same arguments hand it over: it is
never let go in between. Everything else the old state held is let go before
anything new is taken, so a claim with one place passes from one state to the next.

A flow's hold lasts until the step it is `until` has ended, or its state has. When
the flow ends first, the hold passes to the flow that started it, or to the state.
A cancelled flow lets go of its own.

A step holds one thing at a time. When it is come to again, what it held is let go and
taken again, and is that flow's from then on: by another start that leads to it, by a
loop, or for the next entity of a `for_each` that is `in_turn`. A `for_each` that starts
all at once holds one for each, and only a `wait_hold` inside it can wait for them: the
step after it goes on once every one of those has.

## Remembering

A running graph can be written down by the names of its states and steps
(`LogicGraphSnapshot`, `logic/graph/LogicGraphSnapshot.h`) and gone on from: in
another process, under another handle, or in the graph as it is after an edit. A
save, a zone that unloads and an edit in play all go through that one form and
follow one rule.

- **A flow goes on at its step** when a step of that key and kind is still in its
  state. When one is gone, its state starts again from its entry. When the state is
  gone, its graph starts from its beginning; for a graph inside another, that graph
  alone. The log names the state and the step.
- **Time left is time left.** A wait has as many ticks to go as it had. Neither a
  sleeping zone nor an unloaded one runs it down.
- **Events that were kept are kept,** in their order, with their payloads. One whose
  event is no longer declared, or no longer takes that payload, is left out.
- **Holds are taken again** after a load, with what they were given when they were
  first reached. One that had completed or failed is not, and stays so for a later
  `wait_hold`; a save asks each how it stands at that moment, so one that settled
  since the graph last ran counts too. After an edit the leases never lapse: one
  that still asks for the same is kept, one that does not is let go, and what the
  state holds that it did not is taken. It asks for the same when each argument
  comes from where it did, or comes to what it was. So a variable that has changed
  since is no edit, and another slot is. A state that starts again keeps what it
  still holds and lets go of what its flows held. Only a graph whose state is gone
  lets go of everything, and what its first state asks for is then taken anew,
  even when it is the same.
- **Variables and answers** keep their values. A variable that an edit adds, or
  whose type it changes, starts as it would have.
- **Slots of a graph inside another** keep what they were given when it was started.
  One that an edit adds is filled from the step that runs the graph. A changed fill
  waits for the next time that step runs.
- **Choices** go on in their order, and drawn times from the same seed.
- **`for_each` keeps the list** it was given as it was reached, so changing the slot
  meanwhile neither skips an entity nor visits one twice.
- **A graph that has ended stays ended.**

Entities are written by identity. One that has none cannot be found again, and is
nobody after a load.

`LogicGraph` is a `Saved` component (`docs/gameplay/saves.md`): its saved form gains
`"running"` beside the asset and settings, so a save made before the graph had one
starts it from its beginning. `LogicGraphProgress`, a World resource, is where the
serializer finds what `LogicGraphSystem` runs and leaves what it read. The system
takes that up when it first gives the graph its compiled form, in the first tick
its zone is awake. Events announced between the load and that tick are kept for it,
within the same limit, and until then a new save writes what was loaded with them.
A save with a part that does not read is refused whole, and the graph starts from its
beginning; a tag that is no longer declared reads as no value. What reads `"running"`
reads every form of it there has been: a later layout goes under another name, as a
later form of a gained member does (`docs/gameplay/saves.md`).

What a graph did before it was brought back is not in its history, which starts
with *goes on from where it was*.

## On other machines

What a graph changes reaches the other machines as any other change does: a
replicated entity by its snapshot, a sound once by the cosmetic relay, a hold that
only shows something as a lasting fact (`docs/gameplay/responses.md`, "Authority and
the network"). None of that is authored for. The joint itself is the authority's alone and the body
it moves is sent, so a gate raised by a motor rises for everyone (`docs/physics/rigid-bodies.md`,
"Over a network").

How far each graph has got is told too, as a lasting fact
(`docs/architecture/lasting-facts.md`): the state of each graph in it, its flows and
what they wait for, how its holds stand, and its values. A machine that follows
compiles the same graph and puts what it is told in a run of its own, which it never
ticks. So everything that only asks a run answers there as on the authority:

- `Availability` counts it, so a player's own Use prompt says what the graph waits
  for now.
- `graph.waiting` lists it, with the time that is left.

What cannot be known there is not guessed. `RuntimeStateKnown` is false where a graph
listens that nothing was told of yet, or one with a value this machine cannot read: an
entity that has not arrived, a tag this build does not have, a text or list too long to
be sent. A condition on such a value is not known, and neither is whether the graph
listens at an entity that such a slot holds. Each fact is read again every 16 frames, so
a value becomes known once its entity comes.

A condition is asked of this machine's own copy of the World. What it asks about may not
be replicated, or may have changed since, so *available* here means possible, as it does
for a response (`responses.md`, "Availability").

Places in the compiled table stand for steps on the wire. `CompiledLogicGraph::Digest`
travels with them, and a machine whose own compile has another digest follows nothing
of that graph and logs it once: the two run different content.

## What a graph is waiting for

`LogicGraphSystem` keeps the last 4,096 things graphs did, and the console tells
both that and what each is in the middle of:

```
graph.waiting [entity]    the state it is in, how each exit's conditions stand, what each flow waits for and which signal
graph.history [entity]    states entered and left, steps that ran, what a verb answered, what a flow was stopped by
```

The history says which condition of the list settled it when an `if` or an option of a `choose` does not go ahead, and
when an event came but was turned away. A condition that is asked again every tick, on an exit or in a
`wait_until`, is in `graph.waiting` instead. There, one that asks about an event yet to come is *not known*.

A step or a hold that failed is logged once for each entity, step and answer
(`logic.graphs.log_refusals`).

The history is also written into a recording of play, which Kairo plays back on the graph's
map (`play-recordings.md`). Every session Kyusu starts is recorded.

`LogicGraphSystem::EventsListenedForBy` answers which events would bring a graph on if they
happened now, where, and with what. Kairo offers those in a rehearsal
(`docs/editor/kairo-workspace.md`, "Rehearsing").

`AuthoredEventDispatcher::Availability` counts a graph as it counts responses
(`docs/gameplay/responses.md`, "Availability"): *available* when something in it
would act on the event now, *blocked* when something in it listens for that event
there but not in this state, or not on these terms.

## Limits

They are counted when a graph is read, and counted again with everything it runs
when it compiles. One past a limit is refused then, and never cut short while it
runs. The constants are in `LogicGraphShape.h` and `LogicLimits.h`, and the options of a
`choose` in `ChooseStep.cpp`.
A response is held to 4,096 commands, and to the same values and conditions as a graph
(`docs/gameplay/responses.md`).

| A graph has at most | |
|---|---|
| 32 states | its own |
| 256 steps, holds included | its own |
| 1,024 steps | with those of the graphs it runs |
| 16 slots, each a list of at most 16 | its own |
| 64 variables, and 256 exits over all its states | its own |
| 4,096 values: slots, variables, answers and events heard | with those of the graphs it runs, and those kept inside a `for_each` that runs its steps all at once counted once for each entity its list may hold |
| 8,192 conditions, each part of one counted | with those of the graphs it runs |
| 32 options in one `choose` | its own |
| 64 flows at once | with those of the graphs it runs |
| 4,096 steps in one tick, were each of its flows to begin once | with those of the graphs it runs, steps in a `for_each` counted once for each entity its list may hold, and a step that several starts lead to once for each |

The last is an upper bound rather than a measurement: a flow comes to no step twice
without a wait, so its run is at most every step it leads to once. An event that
happens more than once in a tick can begin its flow each time, which this does not
count.

While graphs run, two more hold. Each is a cvar, reports both when it is reached
and when it is over, and is counted in `LogicGraphSystem::Counters`.

| | | Past it |
|---|---|---|
| `logic.graphs.step_budget` | 4,096 steps a tick, over all graphs | graphs whose turn did not come run first in the next tick, longest waiting first, with their events kept. A graph is never stopped half way |
| `logic.graphs.event_capacity` | 256 events kept for one graph until it runs | the event is refused, and the receipt of whoever announced it says so. A graph that listens anywhere, or at an entity only known while it runs, keeps every event of that name until its turn |

## Editing a graph

A graph opens in the Kairo workspace as a map of its states, and of the steps
in each (`docs/editor/kairo-workspace.md`). The card beside it, and the Data
workspace, show the same graph as a sheet: its settings, slots and variables,
then its states, each with its exits, its holds and its steps. A step's card
says what it does and shows what that takes. **Add** on a list of steps offers
each kind of step and each verb by name.

- **Everything named is picked.** A step's `next`, an exit's state, a slot, a
  variable or an earlier answer is chosen from what can stand there, so a step
  offers another step of its own state and an answer only where the wires can
  have come from the step that gave it.
- **A name is changed once.** Giving a state, step, slot, variable, setting or
  answer another name changes it wherever the graph uses it, as one undo step.
- **Deleting a step closes the gap.** What led to it leads to the step after it.
- **What stops the graph from running** is a note on the step it is about, and a
  problem in the list. The whole graph is checked, with the graphs it runs, as
  it is edited; it can be saved unfinished.
- **A graph can inherit another** (`"extends"`). It then states only what it
  changes, element by element by key, and each of those can be reverted. What it
  inherits keeps its name.

To place one, give an entity a **Logic Graph** and pick the asset. Its settings
show below it, each at its default until it is set, and the entity gets **Entity
Slots** with a row for each slot the graph declares (`entity-slots.md`).

## Inspector keys

A graph's document is keyed by its path, as any data asset is
(`$.data.states[0].steps[2]`), and what a step shows by that and the member it
sets: `$.data.states[0].steps[2].arguments.speed.value`. A command in a list is
`k<n>` in place of the path.

| Member's form | Its rows |
|---|---|
| a word: a verb, an event, a tag, a state, a step, a variable, a slot, a choice, an answer's name | `<key>.<member>` |
| a value: `to`, `at`, a time | `<key>.<member>.source` and the rest of a value (`authored-api.md`, "Inspector keys") |
| a time drawn between two | `<key>.<member>.drawn`, `<key>.<member>.between.0.…` and `.between.1.…` |
| `arguments`, `with`, `slots` | `<key>.<member>.<field>.…`, a value for each |
| `parameters` | `<key>.<member>.<parameter>` |
| `when`, `if`, `wait_until` | `<key>.<member>.c<n>.…`, conditions |
| an exit | `<key>.<member>` in a graph, and `<key>.<member>.k<n>.…` in a list of commands |
| `on_refused` | `<key>.on_refused.<reason>`, an exit for each, `*` for any other |
| a list, as `options` | `<key>.<member>.<index>.<member>` |

## Adding a kind of step

Write its entry in a file of its own in `engine/src/logic/steps/` (`graph` is in
`engine/src/logic/graph/`, since it knows what a graph is), name it in
`LogicStepKindList.h` and list it in `LogicStepKinds.cpp`. The reader, the shape
checks, the compiler and the runner know no kind by name. An entry says what part
of a flow it is (`LogicStepPart`), and one that needs its flow kept has no `Run`.

The editor needs nothing more. An entry's `What` is the member that says a step is
of the kind, with the label and summary the editor offers it by, and `Members`
are the others it takes, each a `LogicStepMember`: its name, its form, a label
and whether it has to be there. The reader refuses any other member, the sheet
lays out a row for each by its form, and the map draws an outlet for each that
leads to a step. `Phrase` is how one reads, over those members
(`authored-api.md`, "Phrases"). A form the editor has no rows for is
a new `LogicMemberRowForm`, listed in `LogicMemberRows.cpp`.
