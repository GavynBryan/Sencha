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
| 4,096 values: slots, variables, answers and events heard | with those of the graphs it runs |
| 8,192 conditions, each part of one counted | with those of the graphs it runs |
| 32 options in one `choose` | its own |
| 64 flows at once | with those of the graphs it runs |
| 4,096 steps in one tick, were each of its flows to begin once | with those of the graphs it runs, steps in a `for_each` counted once for each entity its list may hold, and a step that several starts lead to once for each |

The last is an upper bound rather than a measurement: a flow comes to no step twice
without a wait, so its run is at most every step it leads to once. An event that
happens more than once in a tick can begin its flow each time, which this does not
count.

## Adding a kind of step

Write its entry in a file of its own in `engine/src/logic/steps/` (`graph` is in
`engine/src/logic/graph/`, since it knows what a graph is), name it in
`LogicStepKindList.h` and list it in `LogicStepKinds.cpp`. The reader, the shape
checks, the compiler and the runner know no kind by name. An entry says what part
of a flow it is (`LogicStepPart`), and one that needs its flow kept has no `Run`.
