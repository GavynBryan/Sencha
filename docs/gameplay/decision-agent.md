# Decision agents

A decision agent is an entity that chooses its own options. On its own clock it
picks a target from what it remembers, asks its profile's selection table which
option to take, chooses a place for that option if it needs one, and requests
the option's ability. It moves, aims and attacks through those abilities, never
by itself.

It joins three pieces that already stand alone: perception memory
(`docs/spatial/perception.md`), selection tables (`selection.md`) and candidate
evaluation (`docs/spatial/candidates.md`).

Code: `engine/include/logic/decision/`, `engine/src/logic/decision/`.
Tests: `test/runtime/DecisionAgentTests.cpp`, `test/runtime/DecisionContentTests.cpp`.

## What it owns and what it does not

The engine owns:

- **Scheduling.** Each agent decides every `decision_seconds`, staggered by
  entity over that same time, so a crowd does not decide on one tick.
- **Targets.** The target is the nearest remembered subject holding the
  profile's `hostile` tag. Once it has had a target, the agent keeps what it
  last knew after memory lets go.
- **Binding the table.** Inputs are bound by the names the game registers.
- **Running an option.** This covers claims within the agent's group, ruling
  out an option that cannot run (below) or whose claim is full, and cancelling the
  old ability and activating the new one. A pass walks the World for each group's
  members once, when something first asks, so a crowd deciding on one tick
  walks it once per group, not once per agent and option. Only members in the
  pass's thinking partitions count: an ally frozen in a zone that does not
  think is no ally in rosters, claim shares or rallies. Hooks read the same
  list through `GroupMembers`; nothing that changes group tags runs inside a
  pass, so it holds for the whole pass.
- **Choosing a place.** Slots are filled by registered providers, a stale place
  is chosen again, and a group remembers the places its members have visited.
  An agent that may cross zones looks for places in the zone holding its
  target (`docs/spatial/candidates.md`, "Zones and navigation").
- **Sight.** A profile whose `hostile` tag is neither at nor beneath what its
  agent's sight sensor looks for (`SightSensor::LooksFor`), nor above it, can
  never see a target; the first decision of such an agent logs one warning
  per profile.
- **The record.** The last decision is kept for `Describe`, debug drawing and
  a cost figure. `Describe` names each option, what disqualified it and the value
  that had, and the last start that was refused. `Stats` counts ticks, decisions, waits for a place run and
  group counts, so a test bounds the work without a clock.

The game owns:

- the system that calls `DecisionAgents::Run`, and when it is scheduled;
- every input a table reads, registered by name;
- what it adds through hooks: its own clocks, squad state it gathers before a
  decision, and what an option means to it beyond its ability;
- death, aim and presentation.

There is no behaviour tree. A table re-weighs every option each decision, and a
plan's `commits` holds an option until its ability ends.

## The component

`DecisionAgent` holds what the loop tracks: its clock, target, chosen option,
running ability, destination, ruled-out options, last contact and claim. It is
the authority's and rebuilt each run but for its engagement: `engaged`,
`contact_position`, `contact_velocity`, `contact_facing` and
`seconds_since_contact` are run-time fields a save keeps
(`docs/gameplay/saves.md`, "Characters and actors"), so a loaded agent starts
its clock again and chooses from what it last knew; its target is found again
by perception. Nothing else of it is saved. A relocated agent forgets the
place it left (`ForgetDecisionPlace`, its relocation rule): its claim is let go
and it starts again with no target, destination or contact, its running option
left to end on its own (`docs/gameplay/relocation.md`). A game usually provisions it
from its own component with `DerivedComponents`, so it arrives with the entity
at spawn.

An ability reads the decision through the `decision.*` queries
(`logic/decision/DecisionVocabulary.h`): `decision.target`, `decision.destination`,
`decision.sees_target` (sight this tick, not hearing), and `decision.target_within`
and `decision.target_on_left`, from where its memory last placed the target. Each is
unavailable on an entity with no `DecisionAgent`.

## The profile

`DecisionProfile` is a `SENCHA_RECORD` (`docs/gameplay/authored-api.md`, "Data
types") that a game puts in its own data type with `SENCHA_INLINE`, so its keys
sit at the top of the game's file. The options are the game's to declare: a game
record inlines `DecisionOptionPlan` beside its own members, and the game's
`Finish` hands each plan to `DecisionProfile::AddOption`, which refuses a second
plan for the same option.

```json
{
  "hostile": "faction.player",
  "table": "asset://data/combat/soldier.table.sdata",
  "decision_seconds": 0.25,
  "unavailable_seconds": 1.0,
  "options": [
    { "option": "flank", "ability": "asset://abilities/move.sdata",
      "position": "asset://data/combat/flank.sdata",
      "reposition_distance": 4, "position_seconds": 8, "replace_on_arrival": false,
      "claim": { "tag": "claim.flank", "count": 1, "share": 0.25 } },
    { "option": "search", "ability": "asset://abilities/move.sdata",
      "position": "asset://data/combat/search.sdata", "marks_visited": true },
    { "option": "chase", "ability": "asset://abilities/move.sdata", "to_last_seen": true },
    { "option": "reel", "ability": "asset://abilities/reel.sdata", "commits": true }
  ]
}
```

A place is chosen again when one of these happens:

- it is older than `position_seconds`;
- the target has moved more than `reposition_distance` from where it was when
  the place was chosen;
- with `replace_on_arrival`, the agent has reached it.

An option whose evaluation finds nowhere is ruled out for `unavailable_seconds`, and
so is one whose ability the ability system refuses to start (a cost it cannot pay, an
activation condition that fails). The agent hears of a refusal at its next pass,
through `AbilityRequestRefusals`, and decides again at once. The conditions are not
asked before choosing: the option already running is cancelled first, and may own the
very tag the new ability is waiting to see gone.

## When content does not fit

Names in a profile, its table and its place evaluations are matched when they bind,
and again when any of them reloads. What does not match is logged once a binding,
with the name and the file or table it came from. An option it breaks is never
chosen, and the agent's other options go on.

| Fault | Logged as | The option |
|---|---|---|
| an option of the table with no plan in the profile | error | ruled out |
| an option that reads an input the game does not register | error | ruled out |
| a claim tag that is not a registered gameplay tag | error | ruled out |
| an ability that is not defined, or that the agent is not granted | warning, at the first decision that finds it | ruled out until it is granted |
| a table or place evaluation that does not load | error, once until an asset is added or edited, when it is tried again | the agent does not decide without its table; an option is ruled out without its place |
| a table or place evaluation path that names another type of data file | error, with the reason | as one that does not load |
| a place evaluation that does not bind, or asks for more than a place run holds | error, with the reason | ruled out each time it is tried |
| a place evaluation's slot that nothing fills | error | runs if the slot is not required |
| a place evaluation with more than 16 slots for the agent to fill | error | the slots past the sixteenth stay empty |
| a plan for an option the table does not have | error | none to rule out |
| a `hostile` tag that is not a registered gameplay tag | error | the agent never has a target |
| a table entity other than `querier` and `target` | error | what reads it has no value |

A place run holds 256 candidates, 16 criteria and 4096 reachable regions, one buffer
shared by every agent.

## Slots

The engine fills these slots of a place evaluation by name:

| Slot | Holds | Bound when |
|---|---|---|
| `target` | the target as seen, or where it was known to be and its facing | it has or had a target |
| `target_position` | where the target is known to be | it has or had a target |
| `current` | its current destination | it has one |
| `contact` | the last contact carried on along its motion, up to two seconds | it had a target |
| `self` | where the agent stands | always |
| `predicted` | the target walked on for 1.2 seconds, stopped at walls and ledges | it had a target |
| `visited` | places its group reached in the last 30 seconds | always |

A game registers more with `RegisterSlot`, for example its squad's members. It
may also replace a built-in slot by registering the same name.

## Hooks

`DecisionHooks`, all optional. A hook may write components but not add or remove one, nor destroy
an entity: the pass holds pointers to the agents it is deciding for.

| Hook | Called |
|---|---|
| `ProfileOf` | for the profile an agent decides by |
| `Bound` | when a profile's table binds, or binds again |
| `Turn` | every tick before its clocks run; returns Decide, Hold (clocks run, and a decision that falls due goes by, so after it the agent waits for its next one, at most `decision_seconds`) or Skip (left alone) |
| `TargetFound` | when it has a target again after having none |
| `Prepare` | once the target is known, before anything is measured |
| `OptionEnded` | when the running option's ability has ended; not for one refused its first start |
| `OptionChosen` | when it chose an option, or a new place for the one it holds |
| `Stopped` | when nothing qualified |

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
