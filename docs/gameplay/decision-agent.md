# Decision agents

A decision agent is an entity that chooses its own options. On its own clock it
picks a target from what it remembers, takes an exit from the state it is in if one is
open, scores what its profile lets it do there, chooses a place for the best one if it needs one, and requests that option's
ability. It moves, aims and attacks through those abilities, never
by itself.

It joins three pieces that already stand alone: perception memory
(`docs/cards/perception.md`), selection tables (`selection.md`) and candidate
evaluation (`docs/spatial/candidates.md`).

Code: `engine/include/logic/decision/`, `engine/src/logic/decision/`.
Tests: `test/runtime/DecisionAgentTests.cpp`, and `DecisionStateTests.cpp`, `DecisionTacticTests.cpp` and
`DecisionContentTests.cpp` beside it.

## What it owns and what it does not

The engine owns:

- **Scheduling.** Each agent decides every `decision_seconds`, staggered by
  entity over that same time, so a crowd does not decide on one tick.
- **Targets.** The target is the nearest remembered subject holding the
  profile's `hostile` tag. Once it has had a target, the agent keeps what it
  last knew after memory lets go.
- **The facts any agent reads.** The `decision.*` queries (below) answer what a
  rule or a place asks about the agent and its target.
- **Running an option.** This covers claims within the agent's group, ruling
  out an option that cannot run (below) or whose claim is full (an agent holds a claim for as
  long as the option it covers runs, never while it only waits to run it), and cancelling the
  old ability and activating the new one.
- **Allies.** Each pass notes who shares a group with whom, and the `decision.allies.*` queries
  answer from that (below).
- **Choosing a place.** Slots are filled by the queries they name, a stale place
  is chosen again, and a group remembers the places its members have visited.
  An agent that may cross zones looks for places in the zone holding its
  target (`docs/spatial/candidates.md`, "Zones and navigation").
- **What an agent lacks.** `FindDecisionAgentLacks` holds an entity against its
  profile (below). The first agent of a profile found lacking has it logged.
- **The record.** The last decision is kept for `Describe`, debug drawing and
  a cost figure. `Describe` names each option, what disqualified it and the value
  that had, and the last start that was refused. `Stats` counts ticks, decisions, waits for a place run
  and allies left out, so a test bounds the work without a clock.

The game owns:

- the system that calls `DecisionAgents::Run`, and when it is scheduled;
- its own facts, declared as authored queries and named by its tactics and places;
- what it adds through hooks: its own clocks, and what an option means to it beyond its ability;
- death and presentation.

How it turns to its target is another component, `TargetAim` (`target-aim.md`).

There is no behaviour tree. What an agent is in the middle of is its state, and every
tactic of that state is weighed again each decision; `commits` holds one until its
ability ends.

## The component

`DecisionAgent` holds what the loop tracks: its clock, state, target, chosen option,
running ability, destination, ruled-out options and last contact. It is
the authority's and rebuilt each run but for its engagement: `engaged`,
`contact_position`, `contact_velocity`, `contact_facing` and
`seconds_since_contact` are run-time fields a save keeps
(`docs/gameplay/saves.md`, "Characters and actors"), so a loaded agent starts
its clock and its first state again and chooses from what it last knew; its target is found again
by perception. Nothing else of it is saved. A relocated agent forgets the
place it left (`ForgetDecisionPlace`, its relocation rule), but not how long ago it did what: its claim is let go
and it starts again in its first state with no target, destination or contact, its running option
left to end on its own (`docs/gameplay/relocation.md`). A game usually provisions it
from its own component with `DerivedComponents`, so it arrives with the entity
at spawn.

## What can be asked

Rules, place slots and abilities all read the decision through the `decision.*`
queries (`logic/decision/DecisionVocabulary.h`), listed with their arguments in
`docs/reference/vocabulary.md`. All of them answer from what the agent knows, never
from where its target is now, and each is unavailable on an entity with no
`DecisionAgent`. Most used:

| Query | Answers |
|---|---|
| `has_target`, `sees_target`, `engaged` | it remembers a target; sees it this tick, not only hears it; has ever had one |
| `target_distance`, `target_height`, `target_speed`, `target_closing_speed` | from where its memory has the target now; unavailable while it remembers none, even when engaged |
| `seconds_since_contact`, `seconds_unseen_by_target` | since it last sensed the target; since the target last saw it |
| `position_quality`, `option_seconds`, `state_seconds` | the score of the place it holds, 0 once stale; how long its option has run; how long it has been in its state |
| `arrived {within}` | it stands within so many metres (2) of where its option sent it |
| `running_tactic {tag}`, `seconds_since_tactic {tag}` | whether it runs a tactic with that one of its `tags`; since one last ended, so a need can ask for a rest between leaps or attacks |

`attribute.fraction` answers how much of an attribute is left (its `max_attribute`
says what bounds it), and `perception.seconds_tracked` how long it has kept a subject.

### Allies

An agent's allies are the other agents of its group (`ObservationSharing`, `docs/cards/perception.md`)
that have known of a target and stood within its profile's `ally_radius` when the last pass began; 0 is
any distance. One the game leaves alone (`Skip`), or in a zone that does not think, is no ally. Of
more than 32 (`kMostDecisionAllies`) the nearest 32 are counted and the rest ignored; `Stats().AlliesLeftOut`
and `DescribeCost` say how many went uncounted. What an ally is doing is read as it is now, so an agent sees
the choices made before its own in the same pass.

The group here is the `ObservationSharing` one. The agent's claims belong to it too, and a claim's share is taken
from how many agents it has, near or far, but for those skipped or in a zone that does not think: the tags they
carry say nothing of it. An agent in no group claims nothing, so nothing limits it. A World has one `DecisionAgents`,
as each pass writes the groups afresh.

Allies are gathered once for each deciding agent that asks, over every agent in the pass, so a pass costs
agents that decide times agents that think. A question asked outside a pass gathers them again each time.

| Query | Answers |
|---|---|
| `decision.allies.count` | how many |
| `decision.allies.places` | where each is headed, or stands: a slot's points |
| `decision.allies.target_distance`, `decision.allies.nearest_target` | how far the one nearest the target is from it; where that one stands |
| `decision.allies.count_running {tag}` | how many run a tactic with the tag |
| `decision.allies.share_arrived {tag, within}` | of it and its allies, the share that run a tactic with the tag and have arrived |
| `decision.allies.seconds_since_seen` | since it or any ally saw its own target |
| `decision.allies.bearing` | the way their places lie from the target: a slot's point and facing, for a flank to go round |

The first three rows can each be narrowed:

- **`kind`**: `own`, those with the very same profile file, or `other`. A variant of an enemy is another kind.
- **`view`**: `seen` or `unseen` by the agent's target this tick.
- **`target_within`**: metres from the target. An agent that has never known of a target has no ally near it.

What a group does with this is content. Two of a pack in place to pounce is
`{ "query": "decision.allies.count", "arguments": { "view": "unseen", "target_within": 6 }, "require": { "min": 2 } }`.
Gathering before a fight is a state: a tactic tagged as the rally, and exits on `arrived` with
`share_arrived` (one whose move ended this tick because it is there still counts), on `state_seconds` for the longest wait, and on `sees_target`. Native code reads the same
allies through `AlliesOf` (`logic/decision/DecisionAllies.h`).

A game adds a fact by declaring a query (`docs/gameplay/authored-api.md`), usually
`SENCHA_QUERY` on a member of its own component when the fact is stored, or on a method
when it is worked out. It is asked only when a rule that needs it is reached, so a
fact one enemy uses costs the others nothing.

## The profile

`DecisionProfile` is a `SENCHA_RECORD` (`docs/gameplay/authored-api.md`, "Data
types") that a game puts in its own data type with `SENCHA_INLINE`, so its keys
sit at the top of the game's file. It chooses among the tactics of the **state** it is
in, or among one list of **tactics**: one of the two, never both.

### Tactics

A tactic is one manoeuvre in a file of its own (`decision.tactic`), used by any
number of agents: what it does, and what must be true to do it at all.

```json
{
  "label": "Flank",
  "parameters": [ { "key": "least_turn", "default": 60 }, { "key": "share", "default": 0.25 } ],
  "ability": "asset://abilities/move.sdata",
  "position": "asset://data/places/fighting_position.sdata",
  "position_parameters": [ { "key": "least_turn", "value": { "param": "least_turn" } } ],
  "claim": { "tag": "claim.flank", "share": { "param": "share" } },
  "tags": ["tactic.moving"],
  "needs": [ { "query": "decision.has_target", "require": { "expect": true } } ]
}
```

The agent's file lists the tactics it may choose, and says for each when it wants it:

```json
{
  "name": "soldier",
  "hostile": "faction.player",
  "switch_margin": 0.1,
  "tactics": [
    { "name": "flank", "tactic": "asset://data/tactics/flank.sdata",
      "parameters": [ { "key": "least_turn", "value": 90 } ],
      "hold_for": 1.5,
      "prefers": [ { "query": "decision.target_distance",
                     "score": { "curve": { "shape": "band", "low": 4, "preferred_low": 8, "preferred_high": 20, "high": 30 } } } ] },
    { "name": "chase", "tactic": "asset://data/tactics/chase.sdata" }
  ]
}
```

- **`needs`** only pass or fail (`require`), and are the tactic's. **`prefers`** only
  score (`score`), and are the agent's. Either is a consideration, written as `selection.md`
  says; it may ask about `querier`, the agent, and `target`.
- **What an agent may change** is what the tactic declares in `parameters`
  (`docs/gameplay/authored-api.md`, "Parameters"). `{ "param": key }` goes wherever the
  tactic has a number: a need's bounds or arguments, a claim's count or share, a value
  for its place. To change anything else is to write another tactic.
- **`name`** is the agent's own word for the tactic: logs use it, and a variant of the
  agent (`docs/assets/composition.md`) changes one tactic by it. One tactic may be listed
  twice under two names with different values.
- **`hold_for`** keeps it that many seconds once chosen. `switch_margin` is how much better
  another must score to replace it.
- **`tags`** are what the game knows it by, given to `OptionEnded` and `OptionChosen`. A
  game counts attacks by a tag, not by a list of names. `decision.seconds_since_tactic` times each,
  up to eight over all the tactics of a profile (`kMostTacticTags`).

The tactics become the selection table of `selection.md` when the profile binds: an option
for each, in the order listed, asking its needs and then its preferences. So a listed tactic is the
*option* the rest of this page speaks of, at most 64 of them over all its states, with 32 rules
each. They are made again when a tactic's file, the queries or the registered tags change.

A place is chosen again when one of these happens:

- it is older than `position_seconds`;
- the target has moved more than `reposition_distance` from where it was when
  the place was chosen;
- with `replace_on_arrival`, the agent has reached it.

Tactics may share a place evaluation and give its parameters different values in
`position_parameters` (`docs/spatial/candidates.md`, "Parameters"). It is bound once
for each set of values.

A tactic whose evaluation finds nowhere is ruled out for `unavailable_seconds`, and
so is one whose ability the ability system refuses to start (a cost it cannot pay, an
activation condition that fails). The agent hears of a refusal at its next pass,
through `AbilityRequestRefusals`, and decides again at once. The conditions are not
asked before choosing: the ability already running is cancelled first, and may own the
very tag the new one is waiting to see gone.

### States

A state is a situation the agent is in: what it may do there, what takes it out, and
where to.

```json
{
  "name": "soldier",
  "hostile": "faction.player",
  "start": "idle",
  "from_any_state": [
    { "to": "combat", "when": [ { "query": "decision.sees_target", "require": { "expect": true } } ] }
  ],
  "states": [
    { "name": "idle", "tactics": [ { "name": "wait", "tactic": "asset://data/tactics/wait.sdata" } ] },
    { "name": "combat", "switch_margin": 0.1, "stay_at_least": 2,
      "tactics": [
        { "name": "flank", "tactic": "asset://data/tactics/flank.sdata" },
        { "name": "throw", "tactic": "asset://data/tactics/throw.sdata" }
      ],
      "exits": [
        { "to": "search", "when": [ { "query": "decision.seconds_since_contact", "require": { "min": 4 } } ] },
        { "to": "search", "on": "nothing_possible" }
      ] },
    { "name": "search", "choose": "first",
      "tactics": [ { "name": "near", "tactic": "asset://data/tactics/search_near.sdata" },
                   { "name": "wait", "tactic": "asset://data/tactics/wait.sdata" } ],
      "exits": [ { "to": "idle", "on": "done", "tactic": "wait" } ] }
  ]
}
```

- **`choose`** is `best`, the highest score; `near_best`, any that scores within `band_width` of
  the best, so that agents alike do not all act alike; or `first`, the first in the list whose
  needs hold. `near_best` draws again at each decision, so give its tactics a `hold_for`. Only
  `best` takes a `switch_margin`, and `first` scores nothing, so it refuses `prefers` as well.
- **`exits`** are looked at in order, after those in `from_any_state`, and the first that can be
  taken is. All the conditions under `when` must hold; two exits to one state are an "or".
- **`on`** waits for something to happen: `done`, a tactic's ability has just ended (the one
  named by `tactic`, or any in the state); or `nothing_possible`, no tactic in the state can run.
- **`stay_at_least`** is how long the state is kept, in seconds. Neither it nor a running ability
  that `commits` is cut short, unless the exit says **`interrupts`**. An exit on `done` need
  not wait: the tactic is over.

A state may have an empty list of `tactics`: the agent stands idle there until an exit leads out, as one that
knows of no target does.

An exit is also passed over when it leads to the state the agent is in, and when none of the tactics in
the state it leads to could run now: needs, claims and recent failures count. So an agent
does not enter an attack others have already filled. That is judged as if it were there already, so
`decision.state_seconds` in a tactic's needs reads 0; every other answer is the one the decision
already has.

At most one exit is taken a decision, so exits that lead round in a ring cannot spin. The new state
chooses at once, and a `hold_for` of the one before ends. If it chooses what already runs, that carries
on without starting again, and its time with it. It is the same when all it does is: the ability, place,
claim, tags and settings such as `commits`. Its needs and preferences may differ.

`done` is an ability that has ended by itself or been ended by something else, such as a stagger: not
one the agent left for another. It brings the next decision forward to the next tick; whether the exit
is taken is settled then, and not asked again. An agent with nothing to run and no exit to take
stops, and decides again on its clock.

An agent given another profile, or an edit of the one it has or of the tactic it runs, moves to it at
its next decision, even from an ability that commits. It keeps its state where the new one has a state of that name, or else
begins in the start state. It goes on with what it runs where the new one has that by the same name,
with the same ability and claim, and is stopped otherwise.

A profile has at most 16 states, and at most 16 exits from each and from any state; one with more is
refused when it loads.

Time in a state runs on while the game holds the agent. `Describe` prints the state, what took the
agent to it with the values that did, and what became of each exit. A variant of the agent changes a
state or its tactics by name; `exits` have no names, so a list of them is replaced whole.

## When content does not fit

Names in a profile, its tactics and its place evaluations are matched when they bind,
and again when any of them reloads. What does not match is logged once a binding,
with the name, and the profile or file it came from. An option it breaks is never
chosen, and the agent's other options go on. An exit to a state the profile does not have, or
one that names a tactic its state does not list, is an error when the file loads.

| Fault | Logged as | The option |
|---|---|---|
| a rule that asks a query nothing declares, or with arguments it does not take | error, naming the option | the agent does not decide |
| a tactic that is missing, does not load, or is given a parameter it does not declare | error, naming the tactic and its file | the agent does not decide |
| a state nothing leads to | warning | never reached |
| a state that can be stuck with nothing to do: it has no tactic without needs, and no exit leads out of it | warning | the agent stops there until one can run |
| a need or an exit's condition on a time (a query whose answer is in seconds, `"s"`) that holds for less than `decision_seconds` | warning | runs, but the moment can fall between two decisions |
| a claim tag that is not a registered gameplay tag | error | ruled out |
| one of its `tags` that is not a registered gameplay tag | error | runs without the tag |
| more than eight different `tags` over a profile's tactics | error, with how many | runs, but of the tags the one ended longest ago is forgotten, and reads as never |
| an ability that is not defined, or that the agent is not granted | warning, at the first decision that finds it | ruled out until it is granted |
| a place evaluation or an ability that does not load | as a tactic that does not load, once until an asset is added or edited, when it is tried again | the agent does not decide |
| a place evaluation path that names another type of data file | error, with the reason | ruled out each time it is tried |
| a place evaluation that does not bind, is given a parameter it does not declare, or asks for more than a place run holds | error, with the reason | ruled out each time it is tried |
| a place evaluation's slot that names no query | error | runs if the slot is not required |
| a `hostile` tag that is not a registered gameplay tag | error | the agent never has a target |

A place run holds 256 candidates, 16 criteria and 4096 reachable regions, one buffer
shared by every agent.

## What an agent lacks

A profile says what its agent does. Whether the entity it is put on can do that is asked by `FindDecisionAgentLacks`
(`logic/decision/DecisionAgentLacks.h`), which reads both and answers with each thing missing:

| It lacks | When | Without it |
|---|---|---|
| senses | the profile hunts something, and the agent has neither a sight nor a hearing sensor, nor a group to tell it | it never has a target |
| sight of what it hunts | its sight sensor looks for (`SightSensor::LooksFor`) a tag that is not the `hostile` tag, nor above it, nor beneath it | it never sees a target |
| an ability | a tactic runs one that it is not granted, or that nothing defines | it never chooses that tactic |
| a component | it can hold no abilities, or an ability of its tactics acts on a component of the actor's that it has not got (`AbilityDefinition::ActorComponents`) | the ability is refused or does nothing |
| a build profile | its `NavAgent` names none, or one that is no tag | it cannot walk anywhere |
| a group | a tactic claims a place, or a rule of the profile asks a `decision.allies.*` question | any number take that place at once; the question finds nobody |

It is asked twice. In a game, the first agent of each profile that is found to lack something at its first decision
has it logged; an ability is left out, as the decision that finds it missing says so itself. In Kyusu, a level or prefab open for editing
asks it of every entity with a component that takes a profile, with the profile and tactics as they stand unsaved. What
is lacking is listed under Problems, once for each prefab however often it is placed. A selected entity shows the same
as **What it needs**, each with a button that gives it: a component added, a field set, an ability granted, one undo
step each. A walker with no movement profile is told so there too, but it is not a problem, as the engine's defaults
move it.

What it does not see:

- Kyusu asks it of the document being edited, not of the other zones open beside it.
- What a place evaluation asks about allies does not count as asking for a group.
- What a game gives an entity in code as it spawns is not there yet, so it reads as lacking.
- An ability file is read as it was when the level was opened, so one made since then reads as not defined.
- What only an ability's cost or conditions read of its actor is not asked for.
- What is wrong with the profile itself, such as a tag that nothing declares, is not the entity's to mend
  ("When content does not fit").

## The situation lab

Kyusu's Behavior workspace (`docs/editor/behavior-workspace.md`) shows three more sections on any asset that holds a profile. **What if** is a moment set by
hand. **What it does**, above it, is what an agent of that profile would do then, and **Why**, below it, is what became
of each way out and each tactic, with what every rule read and what that was worth.

What can be set comes from the profile itself:

- **It is**: the state it is in and for how long, what it runs, since when, and whether that has just ended.
- **It finds that**: one control for each question its tactics, states and exits ask, however many rules ask it. A
  question may also have no answer, as when there is no target to measure to. Until it is set it reads no, or nought;
  how long ago a tactic ended reads as it does when none has. What the agent runs, and how long it has been in its
  state, are said above and not asked again.
  Each answer stands alone: "has a target" at no does not take away the distance to one, which in a game would have no
  answer.
- **There is room for it**: whether others leave it a place in each claim, and whether each tactic that goes somewhere
  finds a place to go.

The answer is the game's own. `ChooseTactic` (`logic/decision/DecisionTransition.h`) is the whole of a decision once
its questions can be answered: the exits, the hold of a tactic that commits, and the choice. `DecisionAgents` calls it
for each agent, and `DecisionTrial` in the editor calls it with answers set by hand. `GoesOn`, beside it, says for both
whether what was chosen is what the agent does already. When what it chose finds nowhere to
go it decides again without that tactic, as an agent does, and the sheet says what it tried first.

The situation is the editor's and is never saved. It goes by names, so it stands while the profile, or a tactic it uses,
is edited, and the answer follows each edit.

What it does not cover:

- The agent holds every ability its tactics run, and has a group. What an enemy's prefab lacks is said on the prefab
  ("What an agent lacks").
- A place is found or it is not. Which place, and what each was worth, is not shown.
- A tactic already running has its place, and keeps it. In a game the place grows stale, is chosen again, and may then
  not be found.
- An agent that runs nothing has held nothing: `option_seconds` reads 0, where a game counts from the last start.
- An ability that refuses to start is not shown.

## Slots

A slot of a place evaluation names the query that fills it
(`docs/spatial/candidates.md`, "Slots"), and may be called anything. These are the
engine's for an agent's places; a slot whose query is unavailable is left unfilled.

| Query | Answers |
|---|---|
| `decision.target_point` | the target as seen, or where it was known to be and its facing |
| `decision.known_position` | where the target is known to be, the point alone |
| `decision.destination` | where it is headed |
| `decision.contact_ahead` | the last contact carried on along its motion, for up to `seconds` (2) |
| `decision.predicted_position` | the target walked on for `seconds` (1.2), stopped at walls and ledges |
| `decision.visited_places` | places its group reached in the last 30 seconds |

Where the agent itself stands is the slot `querier`, always filled.

## Hooks

`DecisionHooks`, all optional. A hook may write components but not add or remove one, nor destroy
an entity: the pass holds pointers to the agents it is deciding for.

| Hook | Called |
|---|---|
| `ProfileOf` | for the profile an agent decides by |
| `Turn` | every tick before its clocks run, given the seconds that passed in its own time; returns Decide, Hold (clocks run; a decision that fell due is made as soon as the hold ends, and later ones at the times they would have been) or Skip (left alone) |
| `TargetFound` | when it has a target again after having none |
| `OptionEnded` | with the option's name and tags when its ability has ended; not for one refused its first start |
| `OptionChosen` | with the option's name and tags when it was chosen, or a new place was for the one already held |
| `Stopped` | when a decision finds nothing that qualifies, or a new profile lacks what it ran |

## Determinism and authority

It runs on the simulation authority only. Due agents decide in entity order.
Table and place runs are seeded from the agent and its decision count. Place
runs share a tick's work (`DecisionRunSettings::PlaceWork`, 1800), counted in
places looked at (`CandidateRunResult::Weighed`): 100 to start, then one for
each point tried, each place made and each measure a place is put to. It is an
estimate: a place that needs a long path search counts the same as one that
needs a distance. A run starts while less than that is spent, so a tick goes over by at most one run,
and a run dearer than a whole tick still gets its turn. An agent that
finds the work spent keeps its option and waits in line. Only the place
waits: the waiter still decides on its own clock, and if it now chooses an
option that needs no place (a strike, a reaction to being hurt) it takes it at
once and leaves the line; choosing the same option again keeps its turn. Each
tick the budget goes first to waiters standing where a focus is
(`FocusPartitions`, refreshed from streaming each frame), then to the rest,
each oldest first, so a fight in the player's zone is never queued behind its
neighbours' sieges, and with `n` waiting and `r` runs to a tick none waits more
than about `n / r` ticks. A waiter decides afresh instead, at once, when its option is
ruled out, when it would choose another target, or when its target has moved
as far as would make a chosen place stale (the option's
`reposition_distance`); one the pass no longer sees (gone, or in a zone that
does not think) leaves the line. One the game holds this tick keeps its place.
