# Kairo: logic graphs

Date: 2026-12-24. Status: design approved 2026-12-24. The tickets and the review changed the design in
places. A ticket that is built says so.
Scope: authored logic that takes time and involves several entities: a lock-in fight, a puzzle room,
a lift ride, a boss's phases, a storm.

Kairo replaces two cancelled efforts, the T scripting language and LevelFlow. Sencha code was read at
`2d1566026`. Pulse facts come from the dumps listed under "Sources"; where something is worked out
rather than read, it says so.

## Summary

- **Pulse is a good model, and Sencha already has its lower half.** Verbs, leases, queries and events
  cover what most Pulse nodes do. What is missing is the part that *waits*: a flow that stops at a
  step, resumes later, and can be cancelled.
- **Take from Pulse:** flows that wait inside the graph, steps that hold something while they are
  active, conditions that are watched, saving in the middle, and a history of what ran.
- **Change:** no bytecode, no loose flows cancelled by text tags, no targets found by name, no loop
  that can hang a tick.
- **Kairo does not replace** responses, abilities or enemy behaviour. It connects them.

## What Pulse is

Pulse is Valve's node graph for Source 2, found in Counter-Strike 2, Deadlock and Dota 2. Valve has
published no documentation. A `.vpulse` graph compiles to `.vpulse_c`, and in a map a `point_pulse`
entity runs it.

| Part | What it is |
|---|---|
| Graph | Variables, entry points, public outputs, and chunks of instructions over typed registers |
| Cell | A node written in C++. It can keep state for each graph and for each cursor |
| Cursor | One flow of execution. It carries who caused it (`m_hActivator`, `m_hCaller`) and any number of tags |
| Yielding cell | A cell a cursor can stop at: wait, timeline, play a scene, wait for an entity's output |
| Observable | A value that announces changes, so "Wait Until" and "Monitor Observable" can react to it |
| Requirement, selector | Conditions attached to a node, and a node that takes the first or the most specific exit that passes |
| Domain | Which host a graph runs in, and so which nodes it may use: a server entity, the game blackboard, particles |
| Blackboard | Variables shared between graphs |

**How it runs.** An entry point (a method, an event, an entity's output, a changed variable) starts a
cursor. The cursor runs instructions until it finishes or yields. Yielding cells have extra exits for
"while active" and "after cancel". A cursor can start child cursors, race them, queue behind others,
and be cancelled or woken by tag. There are four strengths of cancel, from "finish this step, then
stop" to "stop now".

**Three details worth copying:**

1. *Apply while active.* Several cells set a flag, a parent or an attribute "as long as the cursor is
   active on this node" and undo it when the cursor leaves. Cleanup cannot be forgotten.
2. *It saves in the middle.* The runtime has messages for failing to save or restore a yielded cursor,
   so waiting flows are meant to survive a save.
3. *It records what it did.* History holds each cursor, node, requirement result and time, and the
   editor can open a running graph.

### How it differs from Blueprints

| | Blueprints | Pulse |
|---|---|---|
| A graph is | A class: it inherits, and holds components and functions | An asset an existing entity runs |
| Waiting | Latent nodes, in event graphs only | Built into the flow, at any yielding cell |
| Cancelling | By hand: clear a timer, set a flag | An operation on cursors |
| Reach | Most of the engine's reflected API | What the graph's domain allows |

### How far Valve has taken it

Five CS2 maps in the dump have a graph. Inferno, Nuke and Overpass each hold one check, "is this
Wingman mode?", and ten or eleven entity inputs. Vertigo adds a counter shown on a safety sign. Train is
the only rich one: a lightning storm of 11 chunks and 117 instructions, with a random wait, a random
choice of strike, a flicker timeline, and a kill-by-tag when the round ends.

Pulse is also blocked by default in CS2 workshop addons, where Valve supports `cs_script`, which is
JavaScript. So Pulse is evidence for orchestrating a level. It is not evidence that a graph can
replace a programming language, and Kairo should not try to.

## What Sencha already has

| Pulse | Sencha today |
|---|---|
| Fire an input, call a function | Verbs. Better: typed, and they answer with a reason when refused |
| Apply while active | Leases. `Completes` says when one finishes by itself |
| Value nodes | Queries |
| Entity outputs, global events | Authored events, with an instigator |
| Requirements | Sequence conditions |
| Game blackboard | Counters and gameplay tags, already saved |
| Domain | A verb's scope and prediction class |
| A chunk with no waits | `VerbSequence`, run by a response |
| Cursors, waiting, cancelling, saving mid-flow | **Nothing** |

`docs/deferred.md` already records the gap: a gate cannot open "the moment the last switch's counter is
set", because a response hears only what happens to its own entity.

## The design

### 1. States own flows

A graph is a set of **states**, drawn as boxes, with exits to other states, drawn as arrows. A state has
**holds**, which last as long as it does, and **flows**: steps joined by wires. **A flow always belongs to a state, and leaving the state ends every flow in it and lets
go of everything they hold.**

Pulse lets cursors run loose and finds them again by tag. Train's storm works only because someone
remembered to kill the "lightning" tag at round end. Under Kairo, the storm is a state; leaving it
ends the storm.

Enemy behaviour uses states with exits, and abilities use phases, so designers meet one idea in three
places. A graph that needs no states has one, and the editor need not draw its box.

The rules, so that nobody has to guess:

- **Exits come first.** Each tick a graph tests its state's exits in the order listed, then runs its
  flows. The first exit that passes is taken.
- **One change of state a tick.** Two states that lead straight to each other cost a step each tick;
  they cannot hang it.
- **Changing state happens in one order.** The old state's flows end and let go of what they hold. The two
  states' own holds are compared: the same verb with the same values is kept, the rest are let go, the new
  ones are taken. Then the new state's first steps run. So music held by both never stops, a claim only one
  may hold is free to take, and no step sees a world the old state still has hold of.
- **A start that is already running ignores its event.** It can be set to start over instead. It never
  runs twice at once, so the most flows a graph can have is known when it loads.

### 2. A small set of steps

| Group | Steps |
|---|---|
| Start | on entering the state; on an event at an entity, or from anywhere; when signalled by another graph |
| Do | run a verb; set a variable; signal another graph; announce an event |
| Hold | hold a lease until the state or a named step ends |
| Decide | branch; choose (first that passes, random, shuffled, in order) |
| Wait | seconds, or a random time between two; for an event; until a condition holds; for a hold to complete |
| Combine | all of these; first of these (the rest are cancelled); for each entity in a list, all at once or one at a time |
| Reuse | run another graph as a step |
| Finish | go to a state; end the graph |

A verb step has an exit for each refusal reason it cares about; Pulse's entity inputs have none. A refusal
with no exit is recorded and the flow goes on, as a response does today; a step can also be set to end its
flow, as a response's `on_failure: stop` does.

A hold is **held, waiting, completed or failed**. It is waiting while the entity it is on is not loaded, and is
taken when the entity is there again; so is one whose entity's zone unloads while it is held. It fails when it
is refused for any other reason, or when what it started turns out not to work. A hold step has an exit for
failing. Failing is not completing: a wait for a hold to complete that has no such exit keeps waiting, and the
console and the history say what for. So a wave whose scene is broken never pays its reward, and a fight that
gives its wave a failed exit can still open the gate.

Conditions combine with "all", "any" and "not", and compare any two values: a query with a setting, a
counter with a variable. That is not a formula. It is where the line sits.

A variable has a type, belongs to one running graph, lasts across its states and may hold an entity. A
number that anything else reads is a counter, which already exists.

"For each" takes a list slot, which states the most it will hold, and gives its steps a name for the entity
each is working on.

A graph used as a step runs whole inside the flow that reached it. It has its own states, slots and variables,
its slots and settings are filled by the step, and "go to a state" names only its own. When it ends, the flow
goes on from the step. Leaving the outer state ends it, and what it holds is let go. Its table is unfolded into
the one that uses it, and it counts as many flows as its busiest state. So the number of flows is still known at
load: the most a list holds, times the flows inside. A graph that contains itself is a load error.

### 3. No bytecode and no expression language

About 80 of Pulse's 130 instruction codes are typed arithmetic and comparison, because its value nodes
form a language. T's compiler, VM and tools were estimated at 10,000 to 15,000 lines. Kairo compiles to a
flat table of steps. Values are constants, slots, settings, variables, event fields, query answers
and results, and may be scaled or turned into an entity's frame as a response's are. A calculation a graph needs becomes a query, in C++, with a name.

The cost is real: a designer cannot invent a formula. The gain is that a graph stays readable and
there is no second language to maintain.

### 4. Loops cannot hang

A wire may lead back only if a wait lies on the way round. Anything else is a load error. Abilities
already refuse this as `zero_time_cycle`. Pulse kills a cursor after 20,000 instructions instead, which
finds the mistake during play.

A wire may not lead out of one branch of "all of", "first of" or "for each" except through the step that
joins them. Otherwise a loop could start more flows each time round, and their number would not be known at
load.

### 5. Entities by slot, not by name

Pulse fires at an entity's name, and everything with that name answers. A Kairo graph declares typed
**slots** ("Gate", "Spawn points"), and each placement fills them by picking entities, stored by
persistent identity. One lock-in graph then serves every arena in the game. Numbers that vary by
placement are **settings**, declared with the existing `AuthoredParameters`.

A slot holds one entity or a list, and is required unless it says it is optional. An entity a graph names,
by slot or by variable, can be missing in three ways, and there is one rule for them:

| The entity is | A question about it | A verb on it | "Is it gone?" |
|---|---|---|---|
| in a zone that is not loaded | is not known, so a wait goes on | refused | no |
| destroyed | is not known | refused | yes |
| never given (an optional slot) | is not known | refused | yes |

An entity counts as destroyed only when it was here and ended while its zone stayed, or when a record says it
was destroyed. Not finding it is not enough: it may
have moved to a zone that is not loaded, or still be landing after a load, as a player's body and a spawn kept
with its zone do. `ZoneStateStore` has the records, by zone, and knows what moved. One lookup from an identity to
"here", "destroyed" or "not here" puts them behind one question, and a slot or variable keeps the zone it was
last seen in to ask it with. A run-time entity with no persistent identity is destroyed once its handle is dead,
since nothing can bring it back. A slot or variable that has seen its entity destroyed saves that, since no record
outside a zone's own does.

Slots are entity references in the component's schema, so prefab copies follow them. Response
bindings do not manage that today (`docs/deferred.md`, "A response binding naming another member of
its prefab").

### 6. Watched conditions are asked each tick, only while something waits

Pulse tracks which values an observable depends on. Sencha has ruled out automatic change detection
(`docs/gameplay/authored-api.md`, "Events"). So "wait until" asks its queries once a tick, only for
steps that are waiting now. If a bench shows that costs too much, a query can declare which event
means "ask again". A graph waiting only for events costs nothing.

Conditions suit facts ("no enemies left"); events suit moments ("the lever was pulled"). An event that
fires before a flow reaches its wait is missed, so the editor should warn where a fact would do. A
sensor is the case that will catch people: after a load it does not report someone already standing in
it (`docs/physics/sensor-overlaps.md`, "Across a load"). "The player is in the arena" must be a fact.

A fact can also be unknown for a moment. After a load a sensor waits for the bodies it held, which land some
frames after its zone. Until then "how many are in it" is **not known**, which is not zero, or loading would leave
the fight by its "nobody is here" exit. A condition on what is not known does not pass, and neither does "not" of
it. That is different from a question that does not apply: "is it carrying something", asked of an entity that
cannot carry, is a plain no, and "not" makes it yes, as abilities rely on today.

### 7. One kind of cancel

Pulse needs four because its nodes own the work they started. In Sencha the provider owns it, and
letting go of a lease already winds down properly: a loop plays its end clip, a mix fades, a shake
settles. The rule for designers: **anything that must be undone is held, not done.** A gate locked by
an instant verb stays locked if the fight is cancelled; one held shut opens.

### 8. Ticks, authority and order

- Graphs run in one pass each fixed tick, after responses and before movement. An event delivered in
  tick N resumes a flow in tick N+1, which is the rule responses follow. A signal from another graph, and an
  event a graph announces, go the same way, so when it is heard does not depend on which graph runs first. What a
  verb changes at once, such as a counter, a later graph sees in the same tick; that order is always the same.
- An event is handed to the flow or exit waiting for it when it is delivered, and stays there until that
  graph runs. Nothing can be missed because a graph ran late.
- Only the authority runs graphs. Clients see results through replication, and one-shot sounds and
  effects through the existing cosmetic relay. Graphs are never predicted.
- Graphs run in order of their persistent identity, which a load does not change as it changes entity
  handles, and flows in the order they started. A graph on a spawned entity with no such identity runs after
  those, in entity order, and is seeded from the order it started in; no save holds it. Random choices are seeded from the
  graph's persistent identity and a count kept with it.

### 9. Saving, streaming and edits

- Every state and step has a stable key. A step inside a graph used as a step is named by the whole path to
  it, and one inside "for each" by its entity too, so using a graph twice does not mix them up.
- A save holds, for a running graph and for each graph running inside it:
  - the state's key, or that the graph has ended, so a cleared room stays cleared;
  - each waiting flow's step key and time left, and an event handed over but not yet acted on;
  - which branches of "all of", "first of" and "for each" have finished, and the list a "for each" is working
    through with its place in it;
  - the place of each "in order" and "shuffled" choice, and the count random choices are seeded from;
  - the variables;
  - each hold, and whether it is held, waiting, completed or failed.
- Holds are taken again on load. One that had completed is not, and stays completed for a later wait.
- **What a graph spawns is held.** Run-time enemies are not saved unless marked
  (`docs/gameplay/saves.md`, "What a zone gained"). A wave spawned by an ordinary verb would be gone
  after a load, "none left" would be true at once, and loading would skip the fight. What is held is
  spawned again as it was placed. A save does not say which of a wave were beaten, so how much comes back is
  how it was held: one hold for the wave brings back the wave, one for each spawn point brings back the survivors, at full
  health.
- A hold is for what may start again. A key, a crate or an ally that must stay as the player left it is
  spawned to stay, and its zone saves it.
- A graph pauses when its zone sleeps, and is remembered with the zone when it unloads.
- An edited graph, reloaded in play or found by an old save, follows one rule: a flow whose step is
  still there goes on; if a step is gone, the state starts again from its entry and the log names it.
  Pulse has a warning for a cursor it could not restore; what it does next is not known.
- A slot may name an entity in any zone. Section 5 says what happens while that zone is not loaded.

## Example: a lock-in fight

```mermaid
stateDiagram-v2
    [*] --> Waiting
    Waiting --> Fight: a player is in the arena
    Fight --> Waiting: no player is in the arena
    Fight --> Cleared: both waves beaten
    Cleared --> [*]
```

| State | What it does |
|---|---|
| Waiting | nothing; its exit asks whether a player is in the Arena volume |
| Fight | *Holds:* Gate shut; the fight music. *Flow:* hold wave 1; wait until it completes; wait 2 s; hold wave 2; wait until it completes; go to Cleared |
| Cleared | add 1 to the `arena.cleared` counter; run the reward verb; end |

A wave is a hold that completes when nobody in it is left, counting those still on their way.

One exit covers every way of not being there: the player died, went out through a portal, stepped back
as the gate closed, or loaded a save that put them at a station down the hall. The gate opens, the
music ends and the wave goes, with no step written for any of them.

## Which tool for which job

| Job | Tool |
|---|---|
| One thing happens, answer at once | Response |
| Something over time, or several entities, or a place in a sequence to remember | **Kairo** |
| What a character can do | Ability |
| What an enemy decides | Decision agent |
| New rules, formulas, anything each frame for many entities | C++, exposed as a verb or query |

## What it needs from the engine first

1. **One evaluator.** Responses and abilities each have their own. Kairo must not add a third.
2. **Hearing events elsewhere.** An event reached only the responses of the entity it happened at, so a graph
   could not hear a lever across the room. (Ticket 3 changed this.)
3. **Missing vocabulary.** Nothing spawns a prefab, holds a joint's motor, or says who is in a sensor.
4. **Holds that every machine presents.** The cosmetic relay sends one-shot verbs and not holds. Abilities
   have their own answer, which can be shared.
5. **A place to draw boxes and arrows.** I found none in the editor.

## Alternatives turned down

| Way | Why not |
|---|---|
| Copy Pulse closely, with registers and bytecode | Most of the instruction set serves an expression language Kairo does not want, and Sencha's verbs and queries already do the rest |
| Let responses wait | A response is one pass in one tick; queueing, cooldown and capture all assume that. They share steps with graphs, but not waiting |
| Run orchestration as abilities on an invisible actor | Closest existing fit, but limited to four live records and eight locals, with no parallel flows, no entity slots and no saved form |
| Embed Lua or JavaScript | Gives formulas, but loses static checks, saving mid-flow and visual authoring |

## Limits

These stand as proposed: ticket 5 measured them (`LogicGraphBench`).

| Limit | Value | When exceeded |
|---|---|---|
| States in a graph | 32 | does not load, and says so |
| Steps in a graph | 256, or 1,024 once the graphs inside it are unfolded | does not load, and says so |
| Flows a graph can have at once | 64, counted when it loads | does not load, and says so |
| Entity slots | 16, a list holding up to 16 | does not load, and says so |
| Steps run in a tick, all graphs | 4,096 | graphs not reached run next tick, first, with their events kept. A warning when it begins and a line when it is over, counted, and it fails the bench: it means something is wrong |
| History | 4,096 entries for the world | the oldest is overwritten |

A graph runs whole or not at all in a tick, never half. So the most steps one graph can run without waiting is
counted at load, each of its flows begun once and each list at its fullest, and more than 4,096 is a load error. A graph that loads can
always run.

## Naming

"Kairo" (回路) means circuit, which fits. `CLAUDE.md` allows product names for executables and window
titles, and asks engine types to name their mechanism. So Kairo names the workspace, the feature and
its documentation; the code says `LogicGraph`, and the asset type is `logic.graph`.

## Tickets

Kairo is a general system. A feature is in because logic graphs need it, not because a level has asked.

One ticket at a time, each merged before the next, in the order 0, 1, 2, 3, **7**, 4, 5, 6, 8 and on. The missing
words come before the graphs, so the fixtures of 4 and the save test of 6 use the real ones. **Every ticket leaves less debt than it found, and names
it.** One that cannot is not ready to start. Each passes the gates in `docs/code-checks.md`: layering, no
function made more complex, every special case and duplicate answered, a cold reader, then review. The pull
request lists the debt removed, with the lines and complexity counts before and after.

1 to 7 and 9 are the engine, 8 is content, 10 to 13 are Kyusu. Those that change what a game module compiles
against move the ABI number, and Loss Function with it.

### The engine

**0. Say so everywhere.** `docs/plans/engine-roadmap.md` planned a Lua runtime and required "script-driven
entity behavior" for v1.0; nine other documents pointed at it or at LevelFlow. They point here now, so v1.0
trades one requirement for another. Documents only.
*Debt removed:* two cancelled plans that others still depended on.

**1. One evaluator.** One type reads a value, tests a condition and invokes a verb. Responses and abilities
both move onto it, and graphs start there. Today `VerbSequenceRunner` and `AbilityPass` each do all three.
Abilities have "any", "not" and nesting; responses have none of them, and compare only with
fixed numbers. Everyone gets the full set, and a comparison of any two values.
What only an ability knows (an attribute, a local, its phase's ticks, its trigger) becomes a value the ability
supplies, and the condition on it an ordinary comparison. `SelectionRun` also asks queries, for enemies, but
answers with a score; it is not a condition and stays.
Conditions gain a third result, not known, which passes through all, any and not. It comes only from a query that
says it cannot know yet, or from a value its source says is not known, as a graph's slot will when its entity is
not there. An ability's local that is unset or names an entity that has ended stays a plain no, which "not" turns
into yes, so existing abilities and responses mean what they did.
*Debt removed:* the second evaluator, and with it the reason for `AbilityPass::Holds` (complexity 35) and
`AbilityPass::Number` (19) in the baseline. Settles "Testing a choice in a response's condition".
*Done.* `authored/AuthoredEvaluator.h`; what it means is `docs/gameplay/authored-api.md`, "Values and conditions".

**2. No more verb relays.** A relay is native code activating one binding that a placed entity names. A
response does the same. The Arena template is the only user; it moves to a response.
*Debt removed:* a whole second mechanism: component, serializer, store and system, about 750 lines; and
`AssetType::Script`, an asset kind for a cancelled language. `AssetKindExtensibilityTests` proves with it that a
kind can be added from outside, and keeps proving that with another; the number 7 stays reserved. Settles "Retiring verb relays".
*Done.* An event names its instigator with `SENCHA_EVENT_INSTIGATOR`, so the engine's own are generated too.

**3. Delivery reaches whoever is listening.** Encoding an occurrence and queueing it leaves
`ResponsesSystem`. Responses and graphs both listen, to one entity or to an event from anywhere. What nobody
listens to is not encoded, and listeners are found by source, not by scanning.
*Debt removed:* a second job from a 686-line file, and the scan in `AuthoredEventDispatcher`. Settles
"Skipping the encode of an unheard publish" and "An entity reacting to a counter changing elsewhere".
*Test:* `test/runtime/ResponsesDeliveryBench.cpp` shows no loss.
*Done.* `Announce` is the only way to say something happened; a graph hears it as a receiver, as responses do
(`docs/gameplay/authored-api.md`, "Events"). A binding's `from` says where it listens. Announcing sensor events
is `SensorEventSystem`'s.

**4. The asset, and one form for a list of steps.** `logic.graph`: schema, reader, and a compiler to a flat
table, with the runner for steps that do not wait. It opens no file, and is given the catalogs it checks names
against, as the sequence compiler is. All the steps in section 2 are here. Each kind is an entry in its
own file, so a new one is added and not threaded through a switch. A response's command list becomes the
simplest graph, a straight line that may not wait: same compiler, same table, and every response written today
reads as it is. A command may then also name its exits, which is how a response branches on a refusal.
*Debt removed:* the separate sequence compiler and runner. "Can every state be reached" is written by hand in
`AbilityDefinitionData.cpp` and again in `DecisionStateGraph.cpp`, and "can this loop in one tick" in the first.
One shared walk answers both, and Kairo does not write another. Settles "A sequence branching on a command's
refusal reason".
*Fixtures:* a lock-in; a timed puzzle; a storm; a lift with calls from two floors; a graph used inside another.
*Done.* `docs/gameplay/logic-graphs.md` lists the steps and the limits. A kind of step is an entry in `engine/src/logic/steps/`.

**5. Running it.** A `LogicGraph` component (asset, slots, settings), a store in the World for what is running,
and one system after responses and before movement. History is here and not in an editor ticket: what ran,
what each condition answered, why a flow stopped. The console says **what each graph is waiting for**.
*Debt removed:* a list of leases is taken and probed in `AbilityPass.cpp`, let go in `AbilityLeases.cpp`, and
taken and let go again in `AbilityPresentationSystem.cpp`; one list of holds serves both and graphs. Responses use the same
slots, which settles "A response binding naming another member of its prefab". The event dispatcher's
hand-made ring becomes the `BoundedRing` that ability history uses.
*Tests:* serial and parallel runs agree; two graphs that signal each other end the same whichever entity comes
first; a Use prompt counts what a graph waits for, as it counts responses; a graph put off by the tick limit still gets its event; a claim with one place passes between states;
no allocation in a steady tick; a bench sets the limits.
*Writes:* `docs/gameplay/logic-graphs.md`.
*Done.* `docs/gameplay/logic-graphs.md`, "Running", and `docs/gameplay/entity-slots.md`. Two graphs run one after another and never side by
side, so there is no parallel run to agree with.

**6. Remembering.** Saves, zones that sleep and unload, and reloading an edited graph, through the one rule in
section 9. Older saves load as they are.
*Debt removed:* responses keep their cooldowns as absolute ticks that no save holds, so quitting and loading
clears them. Time left is written one way, for both. Settles that part of "System memory with no saved form".
*Test:* for each fixture, save and load **at every tick**. Nothing is skipped and nothing is given twice.
*Done.* `docs/gameplay/logic-graphs.md`, "Remembering".

**7. The missing words.**

| Name (settled in the ticket) | Kind | What it does |
|---|---|---|
| `scene.spawn_hold` | lease, completes | Spawns a scene at an entity. Over when nobody it spawned is left, counting those still loading. Letting go removes them. If it cannot load it has failed, which is not completing. Uses `SceneSpawnService` |
| `scene.spawn` | instant | Spawns a scene that stays, marked `KeptWithZone` so its zone saves it. `scene.spawned` tells whoever asked which entity it is. The console command `scene.spawn` already has this name; one of them changes |
| `joint.motor_hold` | lease | Drives a joint while held, over its authored motor and never written into it, since `PhysicsJoint` is saved |
| `sensor.occupants` | query | How many things carrying a tag are in a sensor now. Not known until its first sample, and while it waits for bodies after a load |
| `navigation.arrived`, `navigation.failed` | events | An order ended |

Asking a provider about a hold answers yes or no today (`VerbDispatcher::LeaseHolds`), so "failed" has nowhere to
go. It becomes held, completed or failed, for every provider.
*Debt removed:* each provider's own way of ending a dead holder's holds becomes one. Settles "One holder-death
rule for lease providers" and the navigation events entry.
*Done.* `docs/gameplay/authored-api.md`, `docs/navigation/runtime.md`, `docs/physics/rigid-bodies.md` for the motor and
`docs/physics/sensor-overlaps.md` for the occupants.

### Content

**8. Proof in a game.** In Loss Function, with its own pull request: the lock-in, used in two places with
different slots and settings; the timed puzzle; the storm. No C++ for any of them. If one needs it, the
engine is wrong and is fixed before the editor starts.
*Debt removed:* the switch in `use_playground` opens its gate by destroying it. It moves a gate instead. Clients see a destroyed gate today, and a moved one only after Stage 4 of
`docs/plans/physics-overhaul.md`; if that has not landed, this part waits for it in `docs/deferred.md`, and the ticket names the
game's own C++ that its graphs replace before it starts.
*Tests:* played through headless; dying, leaving by a portal, and loading in every state.
*Done.* Loss Function's graph playground, `scripts/graph-playground.sh` there, and the gate in its `use_playground`,
which two machines are tested at. The game had no sequence written in C++ for a graph to replace.

### The engine again

**9. Every machine sees it.** After 8, so that holds have settled before abilities' presentation is
moved. Abilities already do this: each machine follows the replicated state and holds the sounds and lights
itself. That part leaves `AbilityPresentationSystem` and serves graphs too. A machine that is not the authority
then knows the state each graph is in, so its own Use prompt counts what that state waits for, as the authority's does
from ticket 5.
*Debt removed:* a general mechanism locked inside abilities, and `Presenter::Actor` (21)
from the baseline.
*Depends on:* a gate moved by a joint shows on clients only after Stage 4 of
`docs/plans/physics-overhaul.md`, which replicates bodies.
*Done.* `docs/gameplay/logic-graphs.md`, "On other machines".

### Kyusu

**10. A graph as a sheet.** Create, edit and save graphs as rows, with slots picked by clicking in the view.
*Debt removed:* editing a verb's arguments exists twice, in `VerbSequenceRows.cpp` (871 lines;
`SetVerbSequenceValue` is 43, `ArgumentValue` 30) and `AbilityArguments.cpp` (`CommitEdit` is 34). One editor
serves responses, abilities and graphs. Settles "Response inspector: query sources and picking entities in
the view" and "Component fields holding an entity reference".
*Done.* `docs/gameplay/logic-graphs.md`, "Editing a graph".

**11. Boxes and arrows, once.** A shared map: boxes, labelled arrows, pan, zoom, select, drag, undo. It knows
nothing of graphs or enemies. The enemy state map (`docs/plans/enemy-behaviour.md`, 6.5) uses it too. Lines
become an element Shoji draws, as it draws sectors.
*Debt removed:* the animation workspace draws its plots as bars because Shoji has no line; they become plots.
*Done.* `docs/editor/boxes-and-arrows.md`; the line is in `docs/ui/architecture.md`, "Vector shapes". The enemy state map
is not built yet.

**12. The Kairo workspace.** States as boxes, exits as arrows, and inside a state its
flows: steps joined by wires, on ticket 11's map. A step reads as a sentence ("Hold *Gate* shut").
*Debt removed:* `AbilityConditionText` (21) puts conditions into words for abilities alone. One writer puts
any step or condition into words, for all three.
*Done.* `docs/editor/kairo-workspace.md`.

**13. Replay, then rehearse.** *Replay* opens a play session's history on the map. *Rehearse* runs a graph with
no level: fire its events, answer its questions, step time. It is the real runtime driven as the fixtures
drive it, so a rehearsal can be kept as a test. It shows order and cancelling. It does not show whether a
fight feels right, and says so.
*Debt removed:* `AbilityPreviewSession` hosts a World and steps it for abilities alone (`Apply` is 19,
`RunTick` 17). Rehearsing shares that host. Abilities, enemies (6.8) and graphs record in one format.
*Done.* `docs/editor/kairo-workspace.md`, "What it did in play" and "Rehearsing", and `docs/gameplay/play-recordings.md`.
Enemies do not record yet: that is 6.8 of `docs/plans/enemy-behaviour.md`.

## The review

**This is role-play.** I wrote all eight reviewers. Nobody at Valve or Nintendo has seen Kairo, and nothing
here is their opinion. Where a finding rests on Sencha's behaviour, I checked it in the code or its documents.
They were given the approved design first, and all eight turned it down.

| Reviewer | On the approved design | On this plan |
|---|---|---|
| Valve: runtime programmer | No. Its flow limit bites during play | Yes |
| Valve: level designer | No. "I can't see why my gate is shut" | Yes, once 12 exists |
| Valve: multiplayer programmer | No. Clients hear and see nothing | Yes, once bodies replicate |
| Valve: community and workshop | No | **Still no**, until mods have a trust rule |
| Nintendo: planner (level design) | No. "Show me one" | Decides after 8 |
| Nintendo: director | No. It never says when anyone gets to play | Yes |
| Nintendo: quality assurance | No. Loading a save skips the fight | Yes, with the save-at-every-tick test |
| Nintendo: hardware and performance | No. No figure was measured | Decides after 5 |

### What they found

| # | From | Finding | Became |
|---|---|---|---|
| 1 | QA | Save in wave 2 and load: the enemies are not in the save, "none left" is true, and the reward is given | **Worst one.** A wave is a hold that completes. Section 9, ticket 7 |
| 2 | QA | Load while standing in the volume: a sensor does not report who was already inside | "Is a player there" is a fact. Section 6, `sensor.occupants` |
| 3 | QA | The gate's joint is saved. Save while it is held shut and it may stay shut | The hold is never written into the joint. Ticket 7 |
| 4 | Planner | I die and come back at a station. The gate is shut with me outside, for ever | "Player died" became "no player is in the arena" |
| 5 | Planner | I step back as the gate closes, or leave by a portal | The same exit |
| 6 | Runtime | An event fires while its flow is still running. Now what? | Ignored, or starts over, as set. Section 1 |
| 7 | Runtime | "The next flow is refused" is a bug that appears on the busiest night | From 6, the number is known at load. It is a load error |
| 8 | Runtime | Going from phase 1 to phase 2 lets go and takes again: the music restarts, the gate twitches | One order for changing state. Section 1 |
| 9 | Runtime | Two states that exit to each other | One change of state a tick |
| 10 | Runtime | Ship half these steps | **No.** I first agreed and cut eight. The owner put them back: this is a general system |
| 11 | Runtime | Variables are your counters again | **No.** A variable is private to one graph and may be an entity. A counter is public and a number |
| 12 | Level designer | The map stands still and nothing tells me why | History and "waiting for" are in ticket 5, before any editor |
| 13 | Level designer | A mistyped step should not survive until I play | Load errors in 4, shown on the step in 12 |
| 14 | Level designer | I want to add two numbers | **No**, by the owner's decision. Ask for a query |
| 15 | Level designer | I will still wire simple doors with responses | Right, and meant. From 4 they are the same steps |
| 16 | Multiplayer | A client hears no music and sees no gate move | Ticket 9 for what is heard and shown; the gate waits for bodies to replicate |
| 17 | Multiplayer | Which player did it, when four are inside? | The one whose event started the flow; conditions count players |
| 18 | Workshop | A graph can run `save.delete` and `application.quit` | True of responses today too. It belongs to mod support in `docs/plans/deployment-packaging.md`; ticket 0 records it |
| 19 | Director | A system made for one fight makes one fight | Five fixtures of different shapes in 4, three in a real game in 8 |
| 20 | Planner | I read a sequence from top to bottom. Wires make me hunt | Flows are wires, as approved. Laying steps out from top to bottom by default helps, in 12 |
| 21 | Planner | Do not show me `scene.spawn_hold` | Steps read as sentences, in 12 |
| 22 | Planner | I want to try the timing without starting the game | Rehearse, in 13 |
| 23 | QA | An enemy stuck in a wall locks the player in | Partly. "Waiting for" names it, and a wait can be raced against a timer. Ending a fight early is the game's decision |
| 24 | Performance | 256, 4,096: where do these come from? | Guesses. Ticket 5 measures them |
| 25 | Performance | Asking conditions every tick will creep | Only while waiting, none for events; benched in 5 |
| 26 | Performance | Does it allocate during play? | Not in a steady tick; tested in 5 |

### What Gemini found

A real second review, 2026-12-24, of the plan as it then stood.

| Finding | Became |
|---|---|
| "Take, then let go" makes a new state fight the old one for anything only one may hold, and shows its first steps a half-ended world | Right: `claims.hold` with one place would refuse. A state has its own holds, compared on the way across. Section 1 |
| A graph put off by the tick limit can miss its event | Right. Events are kept with the flow that waits. Section 8 |
| A signal depends on which entity comes first | Right. Next tick, like events. Section 8 |
| "For each" names no entity, and lists had no slot | Right. Section 2 and 5 |
| Unfolding gives two steps one key, and multiplies flows | Right about keys: they are paths. The flows were already counted at load; the limit doubles |
| A wave that comes back in full is wrong for things that should stay | Right. `scene.spawn` for those. Holding each spawn point keeps the beaten beaten. Section 9 |
| "Ended" must be saved; destroyed entities; optional slots | Said. Sections 5 and 9 |
| Compare any two values | Right. Ticket 1 |
| Multiplayer after the content | Yes. 8 and 9 changed places |
| Do not build two flow editors | Right, one is built: wires, as the owner approved. Gemini preferred columns, citing a reviewer I had made up |
| Making Kairo a v1.0 blocker is a risk | v1.0 already required a scripting runtime. See "Decisions" for how much of Kairo it needs |
| Tickets 0 to 9 rewrite how abilities, responses and events work | True, and now the first risk |
| Cut Rehearse | **No.** It is the real runtime, not a mock-up, and shares a host that exists. It comes after Replay |

## Risks

- **It grows into a language.** Every "just one more math node" leads there. Section 3 is the line.
- **This is a rewrite of what abilities, responses and events share, not a quick feature.** Tickets 1, 3, 4 and
  5 change code all of them run through. Their existing tests must pass
  unchanged, and Loss Function's with them, before anything new is built on top.
- **Big graphs become unreadable.** States and graphs inside graphs help. They are not a cure.
- **It arrives beside the enemy workspace.** Ticket 11 is shared, so only one of them may be building it.

## Decisions

Answered by the owner on 2026-12-24: states own flows; no formulas in graphs; the first use in a game is a
lock-in fight in Loss Function; Kairo is the name people see and `LogicGraph` the name in code; Kairo is a
general system, so no approved feature waits for content to ask for it; every ticket reduces debt.

v1.0 waits for tickets 0 to 8 and 10 to 12: it ships with the visual editor. Presenting holds on every machine
(9) and replay and rehearse (13) are not needed for it. Building runs to ticket 12, with 9 in its turn.

## Sources

- [SteamDatabase/GameTracking-CS2](https://github.com/SteamDatabase/GameTracking-CS2), commit
  `980913a3`: schemas, `pulse_bindings.txt`, console variables, `pulse_system` strings, and the five
  map graphs. Main source for everything said about the runtime.
- [Source 2 Viewer schema explorer](https://s2v.app/SchemaExplorer/cs2/pulse_runtime_lib): the
  instruction list and the differences between CS2 and Deadlock.
- [ValveResourceFormat, pull request 1480](https://github.com/ValveResourceFormat/ValveResourceFormat/pull/1480):
  the decompiler; firing at a name reaches every entity with it.
- [vpulse-editor](https://github.com/LionDoge/vpulse-editor): the community editor; `point_pulse`, and
  the workshop block.
- Valve's wiki pages on Pulse and CS2 scripting refused automated reading. Only search summaries of
  them were seen; they say Pulse is unavailable to end users.
- The Blueprints column is general knowledge, not checked against a source for this document.
