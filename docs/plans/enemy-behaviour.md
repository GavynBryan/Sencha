# Enemy behaviour: states, tactics and an editor

Date: 2026-12-23. Status: approved 2026-12-23. Step 1, reporting content that
does not fit by name, comes with this document; the steps below follow it in order.
Scope: how an enemy's behaviour is written, what it costs in a crowd, and how it is edited.
Code read at `b453858d1`; Loss Function at `d36c8b0`. Written with a second reviewer, whose
findings and what became of each are at the end.

## What a player and a designer get

1. A designer makes a new enemy in Kyusu without writing code or JSON.
2. An enemy has named states, such as combat and search. For each, a designer sees what it does
   there, what takes it out, and where it goes next.
3. A manoeuvre such as "flank" is a thing with a name and a few settings. A designer picks it for
   any enemy, changes a setting for that enemy alone, and improves it for all of them at once.
4. The editor says what an enemy would do in a situation the designer sets, and why.
5. A fight that went wrong can be opened in the editor and stepped through, with the places each
   enemy weighed shown in the level.
6. A crowd costs what its busiest members cost.

**Done when** the owner builds a new enemy, start to finish, with nobody's help.

## Why the present shape is hard

- The three shipped tables hold 171 conditions. 120 only pass or fail, and 79 of those only
  say which situation the option belongs to ("has a target", "lost it over four seconds ago").
  Each option repeats them, so a state exists but is written nowhere.
- An option lives in two files joined by a name: its scoring in a `selection.table`, its
  ability and place in the profile.
- The numbers a table reads are C++ functions in the game, 35 of them. Many ask nothing about
  Loss Function (distance to the target, seconds since it was seen). What they read about the
  group is gathered for every enemy at every decision, whether its table names it or not, so an
  engaged Soldier runs the ray test only a Threader needs.
- Those names, and the slots a game adds to a place evaluation, are registered when a system is
  constructed, so Kyusu cannot list them.
- A place evaluation's arguments cannot be added in the sheet at all.
- "Flank" is nowhere. It is a name shared by a scoring entry, a plan entry and a 239-line place
  file, whose first ten rules are those of the firing position word for word. What makes it a
  flank is one angle, and nothing says so.
- What an enemy does next cannot be read off anything. It has to be worked out from every option's
  conditions at once.

## Decisions

| Question | Decision | Why not the other way |
|---|---|---|
| State machine or utility? | Both: states say what is possible, and where scores help, they choose among it | Pure states need a transition for every pair of actions. Pure scores need the 79 gates |
| How does an enemy change state? | Each state lists its exits, each a condition and the state it leads to. A short list, "from any state", is checked first | A list of states in priority order, each with an entry condition, hides the answer to "what takes it out of combat, and to where?". It also cannot say "flee until hidden, then stalk" |
| A behaviour tree? | No | It shows order well, but it asks the question afresh from the top each time, so what an enemy is in the middle of has to be kept elsewhere |
| Must every state score? | No. A state chooses the `first` tactic that can run, or the `best` score | Threader options score 1.0 only to win. That is an order, written as arithmetic |
| What is a tactic? | An asset naming an ability, a place, what must be true to run it, and its claim | A new enemy would copy the Soldier's files, as the Praying Man's did |
| Where are its settings declared? | Where the number is used: on the place, on the ability (as today), or on the tactic for what must be true. A tactic gives values, and says which an enemy may change | One list for all would have to be kept in step with the other two |
| Where does its score live? | In the enemy's state | A score means something only against the others beside it |
| Stopping flicker | `stay_at_least` on a state, the switch margin inside a scored one, and a fact for how long ago a state was left | A cooldown setting says less than the fact: "not again within 4 seconds" is then a condition like any other |
| What cannot be left early? | A state inside its `stay_at_least`, and an ability marked `commits`, unless the exit says `interrupts` | Without the mark, either every throw is cut short or nothing can be |
| Events, such as being hurt? | Facts with a time: "hurt under a second ago" | An event falls between two decisions and is lost |
| Where do numbers come from? | Authored queries, asked when a rule reads one | A new registry of facts would be a third way to ask the same thing |
| Variants of an enemy | Existing data composition (`docs/assets/composition.md`), with states and tactics keyed by name | A list without keys is replaced whole, so its parts cannot be changed one at a time. That is why rules inside a place get named settings instead |
| Trying it out | Sliders over the real scorer, and recordings of real play | A simulated arena in the editor would need the game's rules and would disagree with them |
| What death means | Stays in the game | Each game differs |

## The files

**A tactic**, one asset, used by any enemy:

```json
{
  "label": "Flank",
  "ability": "asset://abilities/fact_move.sdata",
  "place": "asset://data/combat/fighting_position.sdata",
  "settings": { "squad_angle_min": 90, "hidden_route": 1.0 },
  "fixed": { "squad_angle_max": 180 },
  "needs": [ { "query": "decision.seconds_since_contact", "require": { "max": 8 } } ],
  "tags": ["lf.tactic.manoeuvre"],
  "refresh": { "seconds": 10, "target_moved": 5 },
  "claim": { "tag": "lf.claim.flank", "count": 1, "share": 0.25 }
}
```

`fighting_position` is the firing position and the flanking position made one, with the angle from
the squad and the worth of a hidden route as settings. Each setting has a label, a unit, a
default and limits. An enemy may change what is under `settings`, and may restate the claim and the
refresh; it is not shown what is `fixed`. The tags are how a game knows an attack or a leap, which
it does today by its own yes or no fields. What a tactic does on arriving (mark the place visited,
look for another) is said here too, as an option says it now.

**An enemy**, one asset:

```json
{
  "hostile": "lf.faction.player",
  "start": "idle",
  "from_any_state": [
    { "to": "gather", "when": [
        { "query": "decision.has_target", "require": { "expect": true } },
        { "query": "decision.sees_target", "require": { "expect": false } },
        { "query": "lf.squad.rallied", "require": { "expect": false } },
        { "query": "decision.seconds_since_contact", "require": { "max": 8 } } ] }
  ],
  "states": [
    { "name": "combat", "choose": "best", "switch_margin": 0.12,
      "tactics": [
        { "tactic": "asset://data/tactics/flank.sdata", "hold_for": 3,
          "settings": { "squad_angle_min": 60 },
          "prefers": [ { "query": "lf.target_dug_in", "expect": true, "weight": 4 } ] }
      ],
      "exits": [
        { "to": "search", "when": [
            { "query": "decision.seconds_since_contact", "require": { "min": 4 } },
            { "query": "lf.target_dug_in", "require": { "expect": false } } ] },
        { "to": "search", "when": [
            { "query": "decision.seconds_since_contact", "require": { "min": 8 } } ] },
        { "to": "search", "on": "nothing_possible" }
      ] }
  ]
}
```

A decision goes:

1. `from_any_state`, then the current state's exits, in order. The first that can be taken is.
   Two exits to one state are an "or".
2. An exit is passed over when a condition fails, when it leads to the current state, or when
   nothing in the state it leads to could run now: needs, claim and recent failures included. So a
   third Praying Man does not enter an attack that two already hold.
3. An exit is also passed over, not waited for, while the state is inside its `stay_at_least` or
   the running ability `commits`, unless it says `interrupts`. One that may not interrupt never
   hides one that may.
4. One change of state a decision, so a ring of exits cannot spin. The new state chooses at once,
   and the running tactic's hold ends. The same tactic with the same settings carries on.
5. `first` takes the first tactic whose needs hold. `best` scores those, as today. A place run that
   finds nowhere rules the tactic out, as today, and the enemy decides again on the next tick.
6. An exit `on: "done"` is taken once the running tactic's ability ends by itself, on the next tick
   and whatever is left of `stay_at_least`; it may name the tactic. An exit
   `on: "nothing_possible"` is taken when no tactic can run. Without one, the enemy stops.
7. An enemy waiting in line for a place still decides on its own clock, so an exit takes it out of
   the line.

Time in a state starts at nought when the state changes, and runs on while the game holds the
enemy. A yes or no fact has a weight and the answer that earns it; only a number has a curve. Both
are terms of today's weighted mean, and either may say what counts when it cannot be measured.
The table's `interrupt` goes:
no shipped table uses it. The trace records each exit weighed, which condition said no, and what
took the enemy to the state it is in.

## Tickets

Each names the debt it removes. Each ends with tests, the checks in `docs/code-checks.md`, a
cold reader, and a merge. Steps run in order.

### Step 2: a crowd that keeps up

**2.1 Measure.** Loss Function's `bench_enemies.sh` at 16, 64 and 256 of each enemy, in an
optimised build, split into sight, sharing, decisions, places and aim. The numbers go in
`docs/plans/evidence/enemy-behaviour/`. No fix is chosen before this.

**2.2 A held group no longer stays in step.** A bug, fixed whatever 2.1 says: an agent's clock runs on
while the game holds it, so everyone released together decides together, then again every time after.
They still decide together once, on release. Letting each wait for its own next turn was tried, and a
Threader landing from a chain then fired late: only one or two shots on landing in a fight, down from
three to eight.
*Removes:* two rules for restarting the clock (`ServeWaiters` and `Run`) become one.

**2.3 What measuring found**, at 256 enemies. The numbers are in
[crowd.md](evidence/enemy-behaviour/crowd.md).

| Suspect | Found | Done |
|---|---|---|
| `SightScan` | over half of sight was testing every enemy against every other, though each looks for one player | an observer tests only what it looks for |
| Finding an agent's profile | a tenth of deciding | matched once a pass |
| `World` finding a component's number (not suspected) | 12 to 14% of the ability pass | a fixed table in place of a hash map |
| Measures ordered by a wrong cost | `backstop` casts rays and ran as if it were arithmetic; `crowding` ran last even when it is arithmetic | each says what it spends |
| The game gathering each member's group | 14 to 21% of deciding | waits for step 3.2, which gathers a group once a pass and removes this code |
| The place budget | four runs a tick whatever each cost: a Soldier's firing position takes eight times a Praying Man's hiding place, and the time follows how many places are put to how many measures | a tick's budget counts that work |
| `ObservationMemorySystem::Share` | under 3% | left alone |
| `GroupRoster`, records, the waiting line, `EscapeRoutesMeasure`'s region search | under 1% each | left alone |

**2.4 The limit.** 256 of one enemy may spend 2.5 ms of a tick seeing, remembering and deciding, on the
machine crowd.md names. Loss Function's `scripts/check_enemy_cost.sh` measures each of its enemies
and fails above that.

### Step 3: facts asked for, not gathered

**3.1 The engine answers what any enemy asks.** `decision.*` gains `has_target`, `engaged`,
`target_distance`, `target_height`, `target_speed`, `target_closing_speed`, `seconds_tracked`,
`seconds_since_contact`, `position_quality`, `option_seconds`, `state_seconds`,
`seconds_since_left` (of a state) and `seconds_unseen_by_target`, which is not the same as how long
the enemy has not seen it. Health is a query over
attributes. A query's first entity is the asker unless the table says otherwise.
*Removes:* those functions from the game, and the Threader's own timer for not leaping twice.

**3.2 The game's own facts become its queries.** Whether the target is rushing it or dug in, its
chains, its attacks, its squad, when it was last hurt: these are Loss Function's rules, so they
stay in its vocabulary and are asked only by a table that names them. The numbers inside them (dug
in means unseen for 3 seconds) become arguments with those defaults, so a designer can change them. What a group gathers is
gathered once a pass, when first asked.
*Removes:* `Prepare`'s gathering of everything for everyone, and Threader work on Soldiers.

**3.3 One way to feed a table.** `inputs`, `RegisterInput` and `CombatSituation` go, and slots are
declared where queries are, so Kyusu can list both.
*Removes:* the second way.

**3.4 A new move ability needs no trick.** Each one guards `navigation.order_over` with "at least
three ticks in", because an order is not under way when it is asked. The query is fixed to answer
for the order just given.
*Removes:* the guard from every move ability.

**Changes the interface between the engine and a game.** Loss Function moves in the same change.

*As built, where it differs:*

- Slots are filled by queries too, so there is one list and no separate declaration of slots.
- `perception.seconds_tracked` already answers `seconds_tracked`, so `decision.*` does not repeat it.
- `state_seconds` and `seconds_since_left` wait for step 4, there being no states yet, and so does
  removing the Threader's own leap timer.
- A rule that asks what nothing declares stops its whole table from binding, where before only its
  option was ruled out. The error names the option. In exchange a table never runs half understood.
- Loss Function gathers an enemy's allies when a rule first asks about them, once a decision, not for
  the whole group once a tick. Deciding for 256 took as long as before in the optimised build: Fact
  Soldier 1.28 ms both times, Praying Man 1.12 before and 1.10 after, Threader 0.97 both times.

### Step 4: states and tactics

**4.1 Settings on a place.** A place evaluation declares settings, and a rule's numbers may name
one, filled in when the file is loaded. The mechanism is the one abilities have; it is shared, not
written again. A rule whose weight comes to nought is left out when the file is loaded, so a firing
position does not pay for the hidden route only a flank wants. A range that is back to front, and a
grid with more points than the place may weigh, are reported against the setting that did it.
*Removes:* the Soldier's flank and firing positions become one file, and so do the near and wide
searches where only numbers differ.

*As built, where it differs:*

- They are called parameters, as abilities already call them, and are written the same way: declared
  under `parameters`, used as `{ "param": key }`, given as `position_parameters`.
- The near and wide searches stay two files until 4.2. Eight numbers differ, and all three enemies
  search both ways, so today each enemy would have to repeat them. A shared tactic will hold them once.
- An item's text for an ability's parameter did not replace the text its effect gave. It does now.

**4.2 Tactics, and one file per enemy.** A profile may list tactics with their scoring, compiled
by the code that compiles a table now. For the length of this step it may still name a table.
*Removes:* nothing yet.

*As built, where it differs:*

- A tactic declares `parameters`, as places and abilities do, instead of a separate list of
  settings and of what is fixed. What an agent may change is what the tactic declares: a claim's
  share or a refresh time is changed through a parameter, not by writing the claim again.
- A tactic that is missing or broken stops its whole agent deciding, with the reason, as a table
  that does not bind does. An enemy never fights half understood.
- `score` with an expected yes or no came with 6.1, and the near and wide searches as shared tactics
  come with the first enemy that uses them, in 4.4.
- 4.8 was done here: a misspelled key would otherwise have been silent in one more kind of file.

**4.3 States and exits**, as above, with the trace. An exit to a state that is not there, a state
nothing leads to, a state that can be stuck with nothing to do, and a condition on a time shorter
than the gap between decisions are reported by name.
*Removes:* nothing yet; it is proven with tests before any enemy moves.

*As built, where it differs:*

- A profile with one list of tactics may leave out `states`: it is one state it never leaves.
- An exit that leads to its own state, one with neither `when` nor `on`,
  and a preference in a state that chooses the `first`, are refused when the file loads.
- A tactic carries on into the next state when what it does there is the same (ability, place, claim,
  tags); what it needs may differ.
- "Can be stuck" is reported where every tactic has needs and no exit leads out. A state with exits
  whose conditions may never hold is not: that cannot be known from the file.
- `on: "done"` is also taken when something else ends the ability, such as a stagger.
- What a state's tactics ask of the time in it is answered as if the enemy were there already.
- `seconds_since_left` came with the Threader in 4.6, the first that needed it, as `decision.seconds_since_tactic`.

**4.4 to 4.6 The enemies move**, one merge each: Soldier, Praying Man, Threader. Before each,
twenty recorded arena fights; after, twenty more. Compared: time in each option, time to first
contact, hits landed, how the fight ended. A difference is explained or fixed. The Threader's
`hold_chain` reads a yes or no as if it were seconds, so it always scores 0.4; it is fixed on its
own, before the comparison.

Three more things about the Threader go with that, all older than step 3. Riding one chain leaves
its other stuck chain out, past its leash: one has run 21 m where 18 is the most, and the ride should
let go of it. That fails the `pressure` smoke now and then. The `dodge` smoke fails about one run in
three on a busy machine, since a level that lands a tick later is another fight; it needs a bound
that holds for all of them. And a comparison must vary when the level lands, not only when the
enemies first decide.
*Removes:* the 79 gates, and scores of 1.0 that exist only to win.
Each enemy names in its exits what its gates only implied.

*As built, where it differs:*

- 4.4 also moved the flags `attack`, `leap` and `rally` of all three enemies to a tactic's tags.
  They sat in one structure of the game's, beside the table; half of it would have been a second way.
- `prayer_move`, which two enemies shared, is `walk_to_place`, and the Soldier searches by it too, so
  that all three can share the search tactics. Before, it searched by its own move, which also fires
  at a target in view; now it fires once it decides to fight, at most a quarter of a second later.
- The near and wide search places become one file with 4.6, when no table names them any more.
- What a table's gates asked is now either the state, an exit, or what a tactic needs. A gate left
  out does not fail to load, and three were: recorded fights showed one, a review two. The
  Soldier's test now lists what each of its tactics needs. For the next enemy, list every gate and
  where it goes before moving any.
- A state is left only for one that has something to do. So a Soldier with no search to take yet goes
  on to its firing place for up to 2 s more, where it used to stand still.
- An exit that cuts a tactic short can undo what the tactic was for. The Soldier first left its
  gathering when contact went stale, and never counted as gathered. It now finishes, as the old one
  mostly did. Cut short, the crowd lost the player in 17 fights of 45 against 10, which may be chance.
- The same start does not always replay the same fight, most likely because background work lands on
  another tick when the machine is busy. So old and new are recorded side by side, in one batch, from
  25 or more starts that differ. Two batches recorded apart showed a loss that was not there.
- Over 25 new starts a map, old and new agree: the crowd is lost as rarely, a hidden player is found
  after 13 s, and the squad spreads as wide. One hunt in 30 never found the player, and none of the
  old one's 30: too few to tell apart.
- What a tactic is held for, and the margin to switch, start again in a new state. So a Soldier backing
  away as it sees the player may turn to fire at once, where it used to finish its 1.5 s.
- Found, and older than this: a Soldier was to wait 4 s for its squad, but the count started again
  with each walk to the gathering place, so about one in five waited longer, up to half a minute. The
  count is now the time in the state, and none passed 4.3 s in 45 fights. Side by side over 45 starts, the crowd
  lost the player in 10 fights with it and 14 without.

*The Praying Man, as built (4.5):*

- Four states: `hunt`, `charge`, `besiege` and `search`. That it cannot hide for good was a gate on
  three options; it is now `charge`, a state that takes the first attack it can and lists no hiding.
- A limit is copied from the table. Two were first worked out from the scores, and both were wrong:
  leaving the hunt at 4 s made it slower to strike, and leaving the siege at 10 s left it standing at
  a ledge. The table said 6 s and 20 s.
- Side by side over 25 starts in each of seven arenas it fights as it did. Three differences:
  - While it has something to do it no longer breaks off to search between 4 and 6 s without contact,
    so a watched one strikes about 0.8 s sooner.
  - It begins a siege only within 3 s of contact, and keeps it up to 20 s. The old one could begin at
    any time up to 20 s, and could leave for a search from 4 s.
  - In a siege it strikes a player within reach. The old one waiting there held back.
- Two conditions were lost at first, both for one beside the player while others hold both striking
  places. In the old table it could not bait 16 s after its last attack, and it searched 4 s after
  contact when nothing else was possible. The first had become the move to `charge`, but `charge` had
  nothing it could do there, and an exit to such a state is refused. So it went off to bait, or stood still, and the crowd
  pushed the player off a platform in 15 fights of 25, against 1. `bait` now needs the recent attack
  itself, and every state but `search` has an exit for when nothing is possible. Over 50 more fights
  neither version pushed the player off.
- For the next enemy: give each state that exit from the start, and look first for the tick at which
  the old and new traces of one start part. That found both.
- The `mixed` arena passed though nobody in it ever noticed the player. The player now drops among
  them, and must be noticed by all four and hurt. In that minute some Praying Men die by the
  enemies' own attacks: a Soldier's round hurts whoever is in its way, and no tactic asks who that is.

*The Threader, as built (4.6):*

- Five states: `fight`, `press`, `climb`, `chained` and `search`. That nearly everything it does needs its
  chain free was a gate on nine of its fourteen options; it is now `chained`, which it enters from any state.
- It enters `chained` once its chain is stuck and no throw is under way (`decision.running_tactic`), so the
  end of a throw is not cut off, and a throw that sticks after the Threader has turned to something else is
  answered at once.
- Two Threaders threw at once in 11 fights of 25, where the old one hardly ever did. An agent let its claim
  go when it chose another tactic, even one that then found nowhere to go, and the throw it covered ran on.
  The engine now holds a claim for as long as what it covers runs, for every enemy.
- A query in a table could not be asked about a tag. It can now, as a verb can.
- `hold_chain` was to be mended before the comparison. It no longer has a score to mend: `chained` takes the
  first it can.
- A rest between leaps is `decision.seconds_since_tactic`, which times the last tactic with a tag. It is by
  tag and not by state, as planned, because one rest covers three tactics in three states. The game's own
  timers of leaps and of attacks are gone, and a component with them.
- A chain ran 21 m because a throw still in the air when a ride or a leap began stuck afterwards, and nothing
  drew it home. `line.retract` now takes one still in the air too.
- The near and wide search are one place file with parameters.
- Compared from 25 starts in each of twelve arenas, it passes as many as the old one in each, give or take a
  fight, and more in two. Pressing, it now throws before it closes in: the old one chased a player who kept
  backing away for up to 23 s without a throw. That took its losses from 14 of 300 to 8.
- Two more things it does differently on purpose. With its chain stuck and a player rushing it while there is an
  opening, it leaps clear and does not ride in: the old table scored both alike and took the first listed.
  And a target 1.5 to 3 m from it that it cannot throw at is too close to press, so it goes on taking an angle
  after 8 s where it once stood still.

**4.7 The old way goes.** A profile no longer names a table, and `selection.table` stops being an
asset of its own. The scorer stays as it is.
An edit of a tactic's own file that changes its ability or claim also reaches an enemy running it:
today the enemy goes on with the old one until it next switches, and only an edit of the enemy's file
is followed at once.
*Removes:* the join by name between two files, and with it a kind of error step 1 had to report.

*As built (4.7):*

- A table could pick at random among options that scored nearly alike, and nothing else could. A
  state now says it with `choose: near_best` and `band_width`, so nothing a table did is lost but
  `interrupt`, whose place exits took.
- An enemy running a tactic is moved only when an edit changes that tactic's ability or claim. A
  new tag, or an edit of another tactic, leaves what it runs and its place in line alone.

**4.8 A misspelled key is an error.** `arguments` and `entities` may hold any key, so the whole
file has to be let off; the leave moves to those two fields.
*Removes:* `AllowUnknownFields` on both schemas. Done with 4.2.

**Changes the enemy file format and the interface for games.** Old files are converted, and 4.7
leaves no second reader behind.

### Step 5: less for each game to write

**5.1 Aiming** moves to the engine: turn rate, lead, error that settles.
*Removes:* `AimWriter` from the game; its 25-branch function is split by what it does.

*As built (5.1):*

- It is a component on the enemy's prefab, `TargetAim`, and not part of the profile: it sits beside
  the eyes and the senses it works with, and enemies sharing a profile may aim differently.
- Two faults went with the move. The game's version worked its angles out along the World's up, wrong
  for an enemy under turned gravity; and it took every projectile to fly straight.
- One small addition: an enemy whose projectile falls aims high enough to hit. Projectiles could
  fall already, and nothing could aim one.
- Stopping an enemy deciding no longer stops it aiming. Loss Function's seizure grants the tag that
  holds the look as well.

**5.2 Group measures** move: how many of a group stand within a distance, what share have reached a
place, the last time any of them saw the target. What a rally is, and when a pack is in position,
stay rules of the game written over them.
*Removes:* the walks and counts under `CombatSquad`; a hook with nothing left to do goes.

*As built, where it differs:*

- `CombatSquad` and `SquadRally` are gone altogether. The questions are the engine's `decision.allies.*`,
  narrowed by kind of enemy, by whether the target sees them and by distance from the target, so "a pack in
  position" is a count with its numbers in the enemy's own file. Whether a target is dug in is still the
  game's rule, over the time since any of the group saw it.
- A rally is a state in the Soldier's file. The game kept a flag for it that was put back at every decision
  while a squad only heard its target, so the squad gathered, set off and gathered again.
- A state may have no tactics, for an enemy that knows of nothing yet.
- Not fixed: a squad of nine searching three hallways sometimes spreads unevenly, most often with one in a
  hallway where `loss_function_hunt_fan` wants two. That test fails 8 times in 40, before this step and after; from
  varied starts it is about 2 in 100. More weight on spreading out, and a gentler dislike of places already
  searched, each only changed which hunts it happened in.
- The hooks that ran before each decision (`Prepare`) and as a profile bound (`Bound`) are gone from the engine.

**Changes the interface for games.** Damage, death and what a hit region means stay in the game.

### Step 6: the Behaviour workspace

The parts useful alone come first, in the sheets Kyusu has. The state map then hosts them.

**6.1 Tactics by their settings.** Pick a tactic, see its settings with labels and units, change
one for this enemy. What is inherited and what was changed look different, with a way back, as
composed assets do today. A yes or no fact is a weight, never a curve.

**6.2 The situation lab.** A control for each fact this enemy reads, and for what a slider alone
cannot say: the state it starts in, how long it has been at it, whether its claim is free, whether
a place was found. The real evaluator runs, and the sheet shows what it does and why.

*As built, where it differs:*

- It is three sections of the profile's own sheet, on any asset that holds one, so a game's enemy has it without asking.
- The agent holds every ability its tactics run. Whether its prefab grants them is 6.3's to say.
- Which place it would go to is not shown: a place needs a level around it, which 6.8 has.
*Removes:* the decision step that existed only inside the loop over agents. The game and the lab call one function.

**6.3 The checklist.** What an enemy's prefab still needs: a grant for each ability used, senses
that can see what it hunts, a movement profile, a group its tags agree with. Each with a button
that fixes it where one can. The checks are step 1's, asked before play.

*As built, where it differs:*

- Tags and group no longer have to agree, so that is not asked. A claim's share was taken from whoever carried the
  group's tag while allies came from `ObservationSharing`; both now come from `ObservationSharing`. What is asked is
  that there is a group when a tactic claims a place or a rule asks about allies.
- It also names a component that an ability acts on in its actor, and a navigation build profile that is missing.
- A missing movement profile is said on the enemy, and is not a problem: the engine's defaults move it.
- A component that itself has to be told something takes two buttons, one to add it and one to choose.

*Removes:* the agents' own second way of counting their group (`GroupRoster`), and the sight warning that only play gave.

**6.4 New enemy**, three ways: a blank one that works (a body, senses, health, and two states,
idle and engage); a variant that extends another and keeps following it; a copy that does not. A
new tag is declared from where it is named, as the animation workspace does.

*How it is built (6.4).* An enemy is a prefab and the definitions it names, and both kinds of file can
already extend another. Nothing in Kyusu could ask for it. So this is one general action on any prefab,
**New from this**, in three parts, each merged before the next:

- **6.4a Variant or copy.** The new prefab extends the one it came from, or is a copy that names it nowhere.
  A list of the definitions the prefab names says which come along; one that holds a decision profile is
  ticked. A variant's definition extends the old one, a copy's is a copy, and the new prefab names the new
  file. All the files are one step, undone together. Working out what the files say is separate from writing
  them, and `ProjectFileSteps` writes them.
- **6.4b What came from where.** A component of a variant says which values are its own and which it
  inherits, with a way back, as data sheets do. The scene's own card says what it extends and includes, and
  changes it. What the variant adds under an inherited object keeps its place when the original changes
  (`docs/editor/scene-composition.md`, "A derived prefab in Kyusu").
- **6.4c Blank, and new tags.** A blank enemy is New from this on a prefab marked `abstract`, which can only
  be built on: a body, senses, health, and an idle and an engage state. The game owns that prefab, because
  what a body or health is belongs to the game. The new-content wheel offers every abstract prefab. A tag
  that does not exist yet can be declared where it is named. The tags come first, on their own
  (`docs/gameplay/gameplay-tags.md`): the game now says which tag it dropped, and a scene no longer loses one
  by being saved. Then a component's tag field takes a new name as well as a declared one, and
  `ObservationSharing`'s group and `ObservationMemory`'s preference became such fields. The blank enemy came last:
  Loss Function's `prefabs/enemy_blank.sscene`, under **New Prefab From** on the wheel. A tag that has to be chosen and
  was not is a problem at its entity, except in an `abstract` prefab, where what is made from it chooses.

**6.5 The state map.** States as boxes, exits as arrows labelled with their conditions, and "from
any state" as a list above, not as an arrow from every box. Choosing a state shows its tactics
and a list of what takes it out. Same documents, undo and problems as the rest of Kyusu.

*As built, where it differs:*

- It is a workspace of its own, Behavior (`docs/editor/behavior-workspace.md`), and opens whatever a game's enemies
  decide with. The lab moved there from the Data workspace, and marks on the map what comes of its moment.
- "From any state" is one box with an arrow for each of its exits, so that they are selected like the others.
- Changing the map by hand, by drawing exits and adding states there, is a change of its own after this one.

**6.6 Curves drawn and dragged.** Nothing in Kyusu edits a scoring curve today: the particle
curve lanes show curves made of keys. This is a new small control for the three scoring shapes.

**6.7 Making a new kind of place.** Generators, measures and slots from pickers, with the
arguments each declares, and any number turned into a named setting. This is the deep end, one
click from a tactic, not where an enemy is tuned.

**6.8 Playback.** A recording from play opens on the map. Scrubbing it moves the lab, and the
places the enemy weighed are drawn in the level, each with the rule that turned it down.
`CandidateTrace` holds this already; the recording keeps it.

*Step 6 removes:* hand-kept agreement between files and prefabs. It adds one workspace and one
curve control, and no new document or scorer.

**Then:** the owner builds a new enemy. Where they get stuck is the next ticket. Changing what
damage or death does, or making a new kind of projectile, still happens outside this workspace.

## Limits this adds

| Limit | Value | When exceeded |
|---|---|---|
| States in an enemy | 16 | the file does not load, and says so |
| Exits from a state, and from any state | 16 each | the same |
| Parameters on a place | 16 | the same |
| Tactics in an enemy | 64, as options today | the same |
| Place runs a tick | 1800 places looked at, as decision-agent.md counts them | agents wait in line, as today, and the wait is counted |

## Risks

- **A fight changes feel.** 4.4 to 4.6 compare before and after, one enemy at a time.
- **Two halves of a move.** Steps 3 to 5 change both repositories. Each ticket lands with Loss
  Function's change ready, so its main always builds against the engine's.
- **The editor is built for the wrong habits.** The mock-up is there to be argued with, and 6.1
  to 6.4 are useful on their own if the map changes.

## What the second reviewer found

Four rounds: the engine, this plan, the whole experience of making an enemy, and the plan again as
that had changed it. The third began with what an author faces today and came to the plan
afterwards. It changed the most.

| Finding | Became |
|---|---|
| Nothing shows what takes an enemy out of a state, or to where | Exits on each state, drawn as arrows. The priority list is gone |
| "Ambush, then flee until hidden, then stalk" cannot be said | The same exits; an enemy remembers the state it is in |
| "Flank" is a file name leading to twelve unlabelled rules | Tactics, and settings on places |
| Composition cannot change one rule of a place: a list without keys is replaced whole | True, and the plan had said otherwise. Settings do it |
| Scores are shown where an order would do, and a yes or no is drawn as a curve | `first` or `best` for each state; a plain weight for a yes or no |
| Listing flank in two states was a way round a missing exit | One state, two exits |
| Numbers inside the game's facts cannot be changed by a designer | They become arguments |
| The sliders ignored the state it starts in, claims, holds and failed places | In 6.2 |
| Starting from a Soldier means deleting a Soldier | A blank enemy that works |
| Half of a decision is about places, and playback showed none | In 6.8 |
| An exit into a state whose claim is full bounces there and back for ever | Such an exit is passed over |
| An exit that must wait hides one that may interrupt | It is passed over too |
| A cooldown is needed: the Threader keeps a timer of its own for one | I had refused it. It is now a fact, `seconds_since_left` |
| "Hidden" was measured by what the enemy sees, not by what the player sees | A fact of its own |
| Attack, leap and rally, which the game reads off an option, had no place | Tags on a tactic |
| A tactic's claim, refresh and needs could not be changed for one enemy | They can |
| Joining two place files costs each what only the other needs | Rules of no weight are left out; settings can be fixed |
| Eight settings are too few for the files to be joined | Sixteen |
| Events, and a third way of choosing | Not taken: facts with a time, and `first` with one tactic, say the same with less |
| Engine facts for being hurt | Not taken: what counts as being hurt is each game's rule |
| A commitment carried into the chain's state blocks it | Changing state ends the hold |
| `interrupt`, the waiting line, a failed place and time in a state were unspecified | Specified |
| Deleting `selection.table` before the enemies move breaks the game | 4.2 to 4.7 |
| Rushing, dug in and rally are the game's rules, not the engine's | They stay in the game |
| Four more things that grow with a crowd | In 2.3 |
| A designer still faces the prefab, the tick guard, hidden slots and undeclared tags | 6.3, 6.4, 3.4, 3.3 |
| Damage, death and projectiles stay outside | Accepted, and said |
