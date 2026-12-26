# Responses

An entity's responses are the authored answers it gives to what happens: to it
-- something entered its volume, a shot struck it, someone used it -- or
somewhere else it listens, as a door does to a lever. Each answer is a binding
-- which declared event it answers and where, its policy, and a sequence of conditions and commands run through the same verbs
every other producer uses. A bumper, a kill floor, a door that opens when shot
with the right weapon and a switch that answers three different things are the
same thing with different data.

| Mechanism | Owns | Knows nothing of |
|---|---|---|
| `AuthoredEventRegistry` (`authored/AuthoredEventRegistry.h`) | which events exist and their typed payloads, declared by the engine and by games | who announces or hears them |
| Producers -- `SensorEventSystem` and any native system | noticing what happened and announcing it, once, at the entity it happened to | who hears it |
| `AuthoredEventDispatcher` (`authored/AuthoredEventDispatcher.h`) | encoding an announcement once, if anyone hears it, and offering it to subscribers and receivers | what they do about it |
| `ResponseListeners` (`logic/ResponseListeners.h`) | which entities' bindings listen elsewhere, by event and place | whether they answer |
| `Responses` + `ResponsesSystem` (`logic/Responses.h`, `logic/ResponsesSystem.h`) | whether an entity answers, per-binding policy and state, the queue, authority, budget, liveness | detection; anything over time |
| `VerbSequence` (`logic/VerbSequence*.h`) | what runs: conditions, then steps in a line, reading named ports | activation policy |
| `LogicStepKind` (`logic/steps/`) | what each kind of step is, for responses and for logic graphs (`docs/gameplay/logic-graphs.md`) | who runs it |

**A producer says what happened, and never to whom.**
`AuthoredEventDispatcher::Announce(entity, event)` is the one way to tell anyone.
Native subscribers hear it, and so do the bindings that listen for it: those of
the entity it happened at, those of any entity that names that one, and those
that listen anywhere (`from`, under "The scene form").

Native mechanics stay native. Damage is an effect, depletion is the owning
component's system, motion is movement's. A projectile applies its damage and,
separately, announces the hit for whatever authored behavior there is; what
nobody listens for costs a few lookups, and is neither encoded nor queued.

## Declaring an occurrence

A game declares its events in its vocabulary hook, as it declares verbs:

```cpp
AuthoredEventDefinition stomped;
stomped.Name = "game.stomped";
stomped.DisplayName = "Stomped on";
stomped.Payload.Children = { /* stomper: Entity, kind: GameplayTag, point: Vector 3 */ };
stomped.Instigator = "stomper";   // the payload field that is who is responsible
(void)events.Declare(std::move(stomped));
```

The struct a producer announces names the event and encodes its payload
(`AuthoredApiDefinition<E>::EventName` and `Encode`). Declare one event
per kind of occurrence -- a different relationship to the subject or a
different payload shape -- not one per weapon or variant: which attack made an
impact is a tag field the bindings' conditions read.

The engine declares the sensor events: `sensor.enter`, `sensor.stay` (every
sample inside, entry included), `sensor.exit` and `sensor.interact`, each
carrying its `activator` as instigator; and `projectile.hit`, announced at what
a projectile strikes, with its `instigator` and the projectile's `kind`
(`docs/gameplay/projectiles.md`).

## Authoring in Kyusu

One component, two presentations, chosen by what the entity is:

- **Trigger** -- a volume brush, or anything with a sensor collider. Draw a box
  with the Brush tool, then **Make Trigger Volume** (the context wheel or the
  palette): one undoable step gives it `volume`, `volume_sensor` and
  `responses`. It draws orange with TRIGGER over it, and an arrow for every
  direction its commands are given. A new one offers an **On Enter** response to
  start from; it is written only once something in it is edited.
- **Behaviors** -- anything else: the same component headed Behaviors, with no
  viewport marks. **Add Behavior** offers every declared event except the
  sensor events; those are offered under **Answers** once the binding listens
  to another entity, which may sense.

A trigger that is only for some, such as a plate that counts enemies, also gets
**Add Component → SensorFilter**: *Only* and *Except* each take a gameplay tag,
and what they keep out neither enters nor exits. Use it rather than a condition
when an On Exit has to undo an On Enter, since an occupant destroyed inside no
longer meets any condition (`docs/physics/sensor-overlaps.md`).

Each binding is a card: what it **Answers**, where that is **Happening at**
(this entity, another picked by name, or any), **Starts enabled**, **Once**,
**Cooldown** and what the cooldown applies to (the binding, or each
instigator), then **Only when** -- conditions, all of which must hold -- and
**Then** -- commands in order. *Add Condition* offers "Entity has…", "Tag is…"
where the event carries a tag, "Value is…", the groups "All of…", "Any of…" and
"Not…", and every query that answers true or false or a number. A number query holds when its answer lies within **At least** and
**At most**; either may be left empty. Each argument
comes from a constant, a port, or an entity, picked by name from any loaded
zone and stored as its persistent identity (clearing one the command may go
without unsets it; one it requires cannot be cleared); new
commands start aimed at the event's instigator, as a bumper launches whoever
entered it. **Problems** lists what does not resolve against the project's
vocabulary, a binding that listens to a slot its entity does not have, and a
volume that would sense nothing.

Every change is one undoable step, and bindings save exactly as written -- an
event or verb a module no longer declares is reported, not dropped.

### The scene form

```json
"responses": { "bindings": {
  "launch": {
    "on": "sensor.enter", "cooldown": 0.5, "cooldown_scope": "instigator",
    "sequence": {
      "conditions": [{ "entity": "activator", "has": ["sencha.character_movement"] }],
      "commands": [{ "verb": "movement.launch", "arguments": {
        "target": { "port": "activator" },
        "direction": { "const": [0, 0, 1], "frame": "self" },
        "speed": 8, "rise": 9 } }] } } } }
```

That is the FPS template's bumper (`levels/bumper.sscene`). Bindings are an
object keyed by stable keys (letters, digits, `_`, `-`): the key is a binding's
identity, so a prefab instance overrides one binding by patching
`bindings.<key>` and leaves the others as inherited.
`bindings.<key>: null` removes an inherited binding, from a placement's patch
or a derived prefab's (`docs/editor/scene-composition.md`). A binding's members:
`on` (required), `from` (below), `enabled` (default true), `once` (default false), `cooldown`
in seconds, `cooldown_scope` (`"binding"` or `"instigator"`), and `sequence`.
At most 32 bindings; more are refused with the entity's name.

`from` is where the event has to happen:

| `from` | Answers it when it happens |
|---|---|
| `"self"`, or left out | at the binding's own entity |
| `{"entity": "<persistent id>"}` | at that placed entity, whenever it exists; its zone may load later |
| `{"slot": "<key>"}` | at any entity in that slot of the binding's own entity (`entity-slots.md`) |
| `"anywhere"` | at any entity, or at none |

So a gate opens as soon as the third switch of a room is counted, without being
touched:

```json
"open": { "on": "counter.changed", "from": "anywhere", "once": true,
  "sequence": {
    "conditions": [ { "tag": "name", "tags": { "any": ["room.switches"] } },
                    { "value": { "port": "value" }, "at_least": { "const": 3 } } ],
    "commands": [ ... ] } }
```

One happening with two ends, such as `link.crossed`, is announced at both. A
binding from anywhere answers it once, at the first.

### Ports

A binding's sequence reads `self` -- the entity it belongs to -- and `source`
-- the entity the event happened at, or none -- then one port per field of its event's payload, by the field's name and kind: an entity, a
vector, a gameplay tag, a number. A tag condition, `{"tag": "<port>", "tags":
{"all", "any", "none"}}`, matches a tag port hierarchically, so an attack
tagged `lf.ctx.attack.charge.strong` satisfies `any: [lf.ctx.attack.charge]`.

A value may also be `{"slot": "<key>"}`: the entity in that slot of the binding's
own entity. In a prefab, name the other members this way and not by id, so that
each copy acts on its own (`entity-slots.md`).

### Conditions

Each of these is a condition, and all in the list must hold. What they mean is
the authored API's (`docs/gameplay/authored-api.md`, "Values and conditions").

| Form | Holds when |
|---|---|
| `{"entity": "<port>", "has": [...], "tags": {...}}` | the entity carries the components and matches the tags |
| `{"tag": "<port>", "tags": {...}}` | the tag matches |
| `{"query": "<name>", ...}` | the answer is within its bounds, below |
| `{"value": <value>, "equals": <value>}` | the comparison does |
| `{"all": [...]}`, `{"any": [...]}`, `{"not": {...}}` | every one, at least one, or the one within does not |

A `value` is a port or a query's answer, with `member`, `frame` and `scale` as
an argument takes them, and is compared with a constant, a placed entity or
another such value. The comparisons are `at_least`, `at_most`, `above`,
`below`, `equals` and `not_equals`; given several, all must hold. So a crate
that answers `carry.ended` can break only when it was wrenched away or lost its
link, and not while its carrier is reloading:

```json
"conditions": [
  { "any": [ { "value": { "port": "reason" }, "equals": { "const": "too_far" } },
             { "value": { "port": "reason" }, "equals": { "const": "parted" } } ] },
  { "not": { "entity": "carrier", "tags": { "any": ["Weapon.Reloading"] } } } ]
```

Conditions nest at most eight deep (`kAuthoredConditionDepth`); a deeper one is
refused when it is read, so evaluating is bounded.

What is written wrongly is reported, and never lets more run than was meant:

- **A condition** never passes, and neither does its opposite. Another part of
  a group can still settle it, as one that holds settles an "any".
- **A member a sequence does not have**, such as a misspelled `conditions`,
  keeps its commands from running.
- **A binding** with a member it does not have, or one that does not read,
  answers nothing.
- **A command** fails in its turn. The commands after it run unless its
  `on_failure` is `stop`, that does not read, the command has a member its
  kind does not take, which may be that one misspelled, or it says nothing that it does
  and does not say `continue`.
- **More than 4,096 commands, 4,096 values or 8,192 conditions** in one response,
  each part of a condition counted, is reported as it compiles, and none of its
  commands run.
- **An `if`** with a condition, or a part of one, that does not resolve is a
  command that fails: neither its `then` nor its `else` runs.

### Query conditions

`{"query": "<name>", "arguments": {...}, "require": {"min", "max"}}` holds when
the answer lies within the bounds, inclusive; a missing bound is open, and with
neither any answer will do. A true or false answer reads as 1 or 0, and
`"expect": true` is shorthand for `"require": {"expect": true}`, the default
for those. A query that answers a number has to say its bounds. The `require`
block is the one selection considerations use (`math/ValueBounds.h`), and numbers
compare as doubles, exactly for any integer a query can answer below 2^53.

A query's argument can be another query's answer, at most eight deep
(`kAuthoredQueryDepth`); a deeper one is refused when it compiles.

### Results

A command whose verb declares a result (`docs/gameplay/authored-api.md`, "What
a verb answers") can name it with `"as"`, and a later command of the same run
reads it as a value, `{"result": "<name>"}`, beside `const`, `port` and
`query`; `member`, `frame` and `scale` apply to it as they do to a query's
answer:

```json
"commands": [
  { "verb": "inventory.take", "as": "taken", "on_failure": "stop",
    "arguments": { "pickup": { "port": "self" }, "into": { "port": "activator" } } },
  { "verb": "equipment.equip",
    "arguments": { "wearer": { "port": "activator" }, "entry": { "result": "taken" } } } ]
```

The compiler refuses `as` on a verb that declares no result, a name used twice,
a `result` that no earlier command names, and a result of a kind the argument
does not take. A result lasts for one run of one sequence: it is not a port,
not saved, not replicated, and no other binding sees it; anything that must
outlive the run is a counter, a tag or a query. A command whose verb did not
answer (it failed, or answered nothing) leaves its name absent, and a command
that reads an absent result fails with `InvalidArguments` naming the argument,
under its own failure policy. A sequence that names no result keeps no result
slots and costs nothing more to run. Content that names a result is refused by
an engine older than this, as `unknown member`.

### Choosing between commands

Commands are the simplest logic graph, a line of steps none of which waits, and
are read, compiled and run as a graph's steps are
(`docs/gameplay/logic-graphs.md`, "Steps"). Beside `verb`, a command may be an
`if`, a `signal` or an `announce`. Where a graph's step names the step an exit
leads to, a command holds a list of commands. They run in place, and then the
line goes on:

```json
"commands": [
  { "verb": "inventory.take", "on_failure": "stop",
    "arguments": { "pickup": { "port": "self" }, "into": { "port": "activator" } },
    "on_refused": { "container_full": [ { "verb": "game.say", "arguments": { "line": { "const": "full" } } } ],
                    "*": [ { "announce": "game.pickup_refused" } ] } },
  { "if": { "entity": "activator", "tags": { "any": ["Participant.Hurt"] } },
    "then": [ { "verb": "counter.add", "arguments": { "name": { "tag": "Count.Taken" } } } ] } ]
```

`on_refused` names the reasons the verb declares, and `"*"` for any other
failure. With `on_failure` `stop` the line ends once those commands have run. A
command inside another is known in diagnostics by the way to it: `command 1
container_full 2`.

## Runtime semantics

### Who hears an announcement, and admission

An announcement is offered to `ResponsesSystem` as it is made. On the authority
it is matched, by pre-resolved event id, against the bindings of the entity it
happened at, found by a cached component id, and against those listening there
by name or anywhere, found in `ResponseListeners` by event and place. No entity
is scanned. Everyone who answers does so in entity order.

Only when a binding answers is the payload encoded -- once, checked against the
declaration, and shared by every binding and subscriber that keeps it. A binding
admits the occurrence unless it is disabled, consumed or cooling down, or its
entity is in a zone that runs no logic. Admitted, it captures what its run
needs: the recipient and its zone partition, the binding's set and sequence keys
and policy, the tick it happened in, and the occurrence.

### When responses run

| Occurrence | Runs at |
|---|---|
| announced during tick N, whichever side of the response pass its producer runs | the response pass of tick N+1 |
| announced by a command running in a response | the next tick's pass: responses never run inside responses |
| a sensor sample taken at the end of tick N | the pass of tick N+1, before movement, as the pass observes it first -- a launch lands on that tick's movement step |
| `trigger.interact` asked during tick N | the pass of tick N+1 |
| announced by a subscriber during the drain | the next tick's pass |

The pass runs ahead of every engine system that applies what a command asks for
(`logic/CommandOrder.h`), as the graphs' pass after it does, so an ability, a
time scale or a movement order asked for by a response takes effect on that
tick. A game's own system that applies queued requests says the same of itself,
with `OrderAfterCommandsAreRun(order)`. Without it, the request may wait a tick.

Within a pass, responses run first-in first-out, each sequence's commands in
authored order. An occurrence that several bindings answer is one entry per
binding, in key order. At most `logic.responses.command_budget` commands run a
pass; what the budget does not reach waits, in order. A full queue
(`logic.responses.queue_capacity`) refuses the occurrence, and the announcement's
receipt says how many bindings admitted it and how many had no room; the refusal
is counted and logged once. Every entity that answers takes a place, so the queue
bounds how many can answer one event: a prefab whose binding listens `anywhere`,
placed more often than the queue is long, fills it with one announcement.

### Policy and state

Each binding keeps its own state; nothing a policy does creates or ends an
entity.

| State | Meaning |
|---|---|
| eligible | admits occurrences |
| disabled | admits nothing until `responses.enable`; authored or set by `responses.disable` |
| cooling | admits nothing from the binding's cooldown, or from that instigator's; all that name no instigator count as one |
| consumed | a once-binding whose conditions held; admits nothing again |

A response is gated twice: at admission, and again when it runs, against the
state then. So two shots that reach a once-switch in one tick open it once,
and a cooldown that began after an occurrence was admitted still holds it back.
The first admitted occurrence whose conditions hold spends a once-binding --
a default shot and a charge shot in one tick still open a charge-only switch.
Conditions that fail change nothing; commands that fail do not undo the run.
Cooldowns start when conditions held.

### Lifetimes

| At the pass | The captured response |
|---|---|
| recipient alive, its zone in logic | re-gated on live state, run, state recorded |
| recipient destroyed since | runs what it captured; records nothing, there being nothing to record on |
| recipient's zone dormant | waits, and runs first at the pass after it wakes; where the event happened does not matter |
| recipient gone with its zone | abandoned here, and saved with the zone, which it comes back with |
| the event's declaration changed since | abandoned: the payload was encoded against the old one |
| the entity's bindings replaced since | abandoned |

So a barrel that announces its detonation and is destroyed the same tick still
runs its response; commands naming `self` meet a stale generational id, which
every verb checks, and what the response needs from the barrel belongs in the
payload. An instigator or other payload entity that ended is likewise a stale
id: a condition on it fails, which is what keeps a bumper from launching what
is gone.

An asset a binding names, of any kind, is loaded with the entity, whether a level
places it or a prefab is spawned. It stays loaded while an entity carries those
bindings, or a response of theirs waits to run (`logic/ResponseAssetHolds.h`), and
an effect that was asked for holds itself until it starts, so the barrel's
explosion is there after the barrel is not. Another machine is told of it later,
and has it from the level or the replicated prefab that placed the entity
(`docs/assets/architecture.md`, "`AssetPreloader`"). Bindings set at runtime hold
what is loaded already and load nothing.

### Authority and the network

Only the simulation authority admits or runs a response. A client neither
admits nor remembers anything; it sees what responses changed through
replication. `responses.enable`, `responses.disable` and `trigger.interact` are
authority-only and refuse on a client.

**A sound, shake or effect a response starts is presented once on every machine.**
When a response runs an instant cosmetic verb (`audio.play`, `camera.shake`,
`vfx.emit`, `decal.place`), the hosting machine presents it and sends the verb with its final
arguments to every connected player, whose machine runs the same verb. Nothing
is authored for this. A host that presents nothing, such as a dedicated server,
still sends it, and the command succeeds. The verb goes with the way what it shows falls: as what answered does when it
runs, by one answer that the host's own effect takes too (`docs/particles/runtime.md`, "Which way they fall"). It is
sent before the host's own answer is known, so one the host turns down, as when it is already playing too
many sounds, is still presented by the others.

A view's shake when an effect strikes it (`docs/gameplay/reactions.md`) and an
animation's gameplay event travel the same way. What an ability presents does
not: it uses cues, which have `AbilityCueLog`, and a cosmetic verb it runs with
`invoke` is presented only by the machines that run the ability. A verb run by a
menu or the console is presented only on that machine.

- An entity the level placed is named by its placed identity, so a sound on a
  crate the response also destroys still finds it. A spawned entity that is
  replicated is waited for until its first snapshot names it, for at most half a
  second. One that is not replicated never gets a name, and is not waited for:
  see "What another machine can be told of" below. When more is
  started in a frame than one datagram holds, what goes in a later frame can
  arrive after its entity is gone, and is skipped.
- A player whose machine lacks the entity, as in a zone it has not loaded or a
  spawned one whose first snapshot has not arrived, skips that verb.
- A sound with a point and no entity is played on every machine, and its
  definition decides how it fades with each listener's distance.
- A player who joins later hears nothing from before, except what was still
  waiting to be sent.
- What cannot be sent is presented by the host alone: text
  past 256 bytes, a list or record of more than 64 values or more than three deep, an unregistered tag,
  more than 16 arguments, a verb name past 64 bytes, a verb
  that fills more than one datagram, or one that names an entity no other machine can be told of and does not leave it out.

| Limit | Value | Past it |
|---|---|---|
| Verbs logged in a frame, and verbs waiting for room (`CosmeticVerbLog::kCapacity`) | 128 each | the newest is presented by the host alone |
| Sent to one player a frame | one datagram, about 1,100 bytes | the rest go in later frames, oldest first, for half a second |
| A player's reliable window | half of its 32 datagrams | that player misses what is started until some are acknowledged; the other half is for what lasts, zones, cvars and a game's messages |
| Late arrival | 1 second after it was sent | not presented |

**What content holds is held on every machine.** A cosmetic lease the authority
takes with `RelayToPeers`, such as the music, weather or light a logic graph holds,
is told as a lasting fact (`docs/architecture/lasting-facts.md`) rather than as
something that happened: each machine takes the same lease, and lets go when the
authority does. One who joins in the middle hears the storm that is on. A hold on
an entity that is not here is taken as it arrives, and taken again if it goes and
comes back (`PresentedHolds`). One this machine cannot take for any other reason is
tried again about once a second: `net_status` counts those until they are taken, and
the log says when there begins to be one.

`net_status` counts the losses under "cosmetics": the first three on the host,
the last on the client. The host logs when losses start and when they have
stopped. The mechanism is `NetCosmeticRelay` (`net/NetCosmeticRelay.h`). Game
code that runs a cosmetic verb only on the authority sets
`VerbInvocationSource::RelayToPeers` to have it presented everywhere.

#### What another machine can be told of

One rule, `IsReplicated` (`net/ReplicationSnapshot.h`), says whether an entity without a name on the wire will get one: it
is alive and carries `NetReplicated`. Relayed verbs and ability cues both use it. An entity it turns away is left out at once
where its argument says so (`SENCHA_OMIT_UNREPLICATED`), as the `target` of `audio.play` and `decal.place` does, and the rest is
sent. Give such a sound a `point` as well: one that fades with distance is refused where it has neither.

Any other verb that names the entity is not sent. That covers the `subject` of `camera.shake` and `camera.fov_scale`, where none
means every view: a shake for one thing's view must not shake everyone's.

So for a shot that leaves a mark and names what it struck:

| What was struck | What another player sees |
|---|---|
| A replicated crate, moving or not | The mark on the crate, at the nearest point of it to where the shot struck. The wall behind stays clean |
| The level | The mark on the wall |
| A crate placed in the level that is not replicated, so each machine moves its own | From a response, the mark on their own crate if it is within a metre of the point, and otherwise none. From an ability cue, which does not send placed identities, none on the crate |
| A crate spawned while playing that is not replicated | No crate, and no mark on one |
| A replicated crate that is destroyed before its first snapshot | As the row above |

Where the target is left out, the mark lands on whatever stands still at the point, as it does for a shot at the level. A wall
takes it only if it is within half the mark's `depth` of the point, 5 cm for a mark 0.1 m deep. So a hole in a crate that
only the shooter has can show on a wall the crate leans against. Replicate what players shoot at.

### What persists

Bindings are scene data. Runtime state -- disabled and consumed bits -- rides
in the save form of the same component: written with the purpose `Save`
(`SceneRecordPurpose`), a binding whose enabled state differs from its start
gains `"enabled"` and a spent once-binding gains `"consumed": true`; reading
takes `consumed` back into its bit before the bindings are interned, so it is
never an authored member. A level entity's responses are then kept like any
other `Saved` component, as a patch against what the level authored
(`docs/gameplay/saves.md`), so state is remembered per binding key; a binding
whose key is gone takes its state with it. The authored form, which Kyusu
writes, holds no state. When an
entity's bindings change at runtime or in Kyusu, state follows the key, and
only while the binding's text is unchanged.

What cools and what waits to run are kept in `ResponseMemory`
(`logic/ResponseMemory.h`), a World resource, and saved with the binding they are of:

```json
"cooling": [{ "remaining_ticks": 24, "instigator": "3f…" }],
"waiting": [{ "event": "test.struck", "at": "9a…", "payload": { … }, "turn": 3 }]
```

- A cooldown is the ticks that are left. One that holds back a single instigator
  names it by identity, so it holds whoever comes back as it; for one without an
  identity nothing is written.
- A waiting response keeps its event and its turn, so several run in the order they
  were admitted. It takes its commands and slots from the entity as it is then.
- `Responses::Remembers` is set for as long as there is any of it, which tells a
  zone's capture that the row alone does not say what to write.

Responses that wait for a sleeping zone, or were loaded with one that has not run
yet, are not counted against `logic.responses.queue_capacity`. They were each
admitted within it, and go ahead of the queue when their zone runs. A zone that
sleeps hears nothing, so what waits for one is at most what the queue held as it fell
asleep, plus what a save brought.

A cooldown runs down while its zone sleeps, and stands still while its zone is
unloaded. A graph's wait stands still in both (`docs/gameplay/logic-graphs.md`).

What a save says of a binding that does not read is left out and reported; the
binding's other state is kept.

### Hot reload

Compiled bindings are checked once per pass against the verb, query and event
catalogs and the tag vocabulary, and recompile when any moved; a data asset a
command names is checked by its reload stamp. An event retired or re-declared
with a different payload is reported against the bindings that name it, and
responses captured under the old declaration are abandoned.

## The vocabulary

| Name | Kind | Does |
|---|---|---|
| `responses.enable {entity, binding = ""}` | verb, authority only | lets a binding -- or all of them -- respond again |
| `responses.disable {entity, binding = ""}` | verb, authority only | stops it until enabled |
| `trigger.interact {activator}` | verb, authority only | announces `sensor.interact` at every volume the activator stands in, at the next pass |
| `interact.use {activator, range, origin?, direction?}` | verb, authority only | announces `interact.use` at the one entity the ray strikes first, through one world link, when it answers ("Use") |
| `sensor.enter`, `sensor.stay`, `sensor.exit`, `sensor.interact {activator}` | events | a sensor volume's occurrences |
| `interact.use {activator}` | event | the entity was used: it was what the activator's ray struck |
| `joint.broken {a, b}` | event | this joint broke (`docs/physics/rigid-bodies.md`, "Authored joints") |
| `joint.set_motor {joint, mode, target = 0, strength?}` | verb, authority only | drives a hinge or a slider |
| `carry.take {carrier, body, ...}`, `carry.drop {carrier, throw_speed = 0}` | verbs, authority only | `docs/gameplay/carrying.md` |
| `carry.ended {carrier, body, reason}` | event | this was carried, or was carrying, and was let go without `carry.drop` |
| `attribute.crossed {attribute, threshold, before, after, direction, instigator}` | event | one of this entity's attributes passed a declared threshold (`docs/gameplay/abilitykit.md`, "Settling") |
| `seat.enter {occupant, seat}`, `seat.leave {occupant}` | verbs, authority only | `docs/gameplay/seats.md` |
| `movement.launch {target, direction, speed = 10, rise = 0}` | verb, authority only | `docs/gameplay/movement.md`, "Launch" |

## Use

`trigger.interact` is the area form: every volume the activator stands in
answers. `interact.use` is the conventional Use: exactly one entity answers,
the one the activator points at. The verb casts a ray -- the activator's aim
(`controller/Aim.h`), unless the invocation names an `origin` and a `direction`
-- and takes the first body it strikes within `range`. Trigger volumes are
passed through; nothing behind the first body is considered, so a wall in front
of a terminal is what is struck and the terminal is not used. When the struck
entity's responses answer `interact.use`, it is announced there with
the activator as its instigator, and runs at the next pass like any other.

The verb takes `activator`, `range`, and optionally `origin` and `direction`.
It is refused on a client, for a dead activator, and when nothing in range
answers (a zero range, or a target whose bindings are all blocked); a negative
range or a zero-length direction is `InvalidArguments`. The verb and the
occurrence share a name; verbs and events are separate catalogs, and a binding
names one as `verb` and the other as `on`. `FindUseCandidate` is read-only, so
a prompt and a press ask the same question. The ray starts on the side of a link the
eye really is, though the rest of them has not gone through (`docs/zone/links.md`, "Which side a shot starts on").

A game binds a press to it with an ability, the same way as any other press:
an `ability.definition` whose `input_default` names the game's action and whose
phase invokes `interact.use` with `activator: {port: actor}` and the game's
reach as `range`, granted to the pawn. The action, the reach and the direction
are the game's data; the engine names none of them. A usable thing needs only a
collider and a binding `on: interact.use`; its `once`, `cooldown`, `enabled`
and conditions mean what they mean for any binding.

### Availability

`AuthoredEventDispatcher::Availability(subject, event)` asks whether anything
would answer an event at a subject now, without announcing it: responses, and a
logic graph that waits for it (`docs/gameplay/logic-graphs.md`). Nothing is
queued or changed, and responses evaluate it with a runner and ports of
their own, so it is safe from inside a running response. The bindings that listen
to the subject by name, or have it in the slot they listen to, are its responses
too, unless their zone runs no logic; those that listen anywhere are not, or an
alarm that hears every use would make every wall usable. So such an alarm hears
the uses of things that answer a use, and not a press at a bare wall, which is no
use of anything. `FindUseCandidate`
(`logic/InteractUse.h`) is the verb's own lookup with that answer attached: what
a press would reach for, for a prompt to name. The answer has three levels --
`Unanswered` (nothing answers: not a candidate), `Blocked`, `Available` --
and says whether runtime state was part of it:

| | Disabled, consumed, cooldown | Conditions | `Available` means |
|---|---|---|---|
| Authority (`RuntimeStateKnown`) | judged | judged | nothing stops it now |
| Client | not judged: never replicated | judged against the client's copy | possible; the authority may refuse |

`RuntimeStateKnown` is true for something nobody listens at, on a client as well: there is
no state to be unsure of. For what a logic graph listens for, a client is told where the
graph has got to, so it is known there too (`logic-graphs.md`, "On other machines").

A client loads the level itself, so it holds the authored bindings and can
discover candidates; it does not hold their runtime state, and judging the
authored bits or an empty cooldown table would be judging what it never heard.
A client's `Blocked` is likewise its own reading of a condition, not a verdict.
On either side the answer is an early look, not the decision: admission and the
pass judge the binding again when the occurrence arrives and when it runs.

## Diagnostics

Kyusu lists a binding set's problems beside it. At runtime, a sequence's
diagnostics are logged once each time it compiles. A response whose command the
verb did not accept logs its first failed command at warning level, with the
answer `DescribeVerbAnswer` gives (`docs/gameplay/authored-api.md`, "What a verb
answers"):

```
responses: '41:1'.take command 1 (inventory.take) refused: container_full
```

Each entity, binding key, command and answer is logged once. The system keeps
one bounded set of 256 hashes of those four (2 KB, nothing per binding or
entity); when it is full, one line says further failures are counted and not
logged. The set empties when a zone detaches, which every level change does.
`logic.responses.log_refusals` turns the lines off; it is on by default in
development builds and off in release builds, and the counters do not depend on
it. `LogicFlowOutcome` carries the first failed step, its verb, admission and
detail. `ResponsesSystem::Stats()` counts entities an announcement was matched
against, admissions, gated and run responses, invoked and failed commands,
refused admissions and abandoned responses. `test/runtime/ResponsesDeliveryBench.cpp` measures announcement and pass
costs and asserts that warmed paths do not allocate.

## Inspector keys

`ResponsesEditorAdapter` keys each binding's rows `b.<key>.`: `on`, `from`,
`from_entity` while it listens to another entity, `from_slot` while it listens to a slot, `enabled`, `once`, `cooldown`, `cooldown_scope`, and `s.` followed by the sequence's own
keys. `VerbSequenceRows` (`editor/common/src/vocabulary/VerbSequenceRows.h`)
keys a sequence's rows so an edit names what it changes: `conditions` and
`commands` are the lists, `c<i>` and `k<i>` their entries; a command has
`k<i>.verb`, `k<i>.on_failure`, `k<i>.as` (only where the verb declares a
result; empty names nothing) and `k<i>.arg.<name>.source|value|frame`, whose
source may be "Result of" when an earlier command names a result of a kind the
argument takes, or "Query": `.value` then picks the query, or one member of a
record it answers ("reach: distance"), and `k<i>.arg.<name>.arg.<name>.…` is what
it is asked with. Picking another port, query or result keeps the `frame` and
`scale` the value had. A command's card lists the reasons its verb may refuse with and
what it answers; a
condition has `c<i>.entity`, `c<i>.tag`, `c<i>.has`, `c<i>.tags.all|any|none`,
`c<i>.query`, `c<i>.expect` (true-or-false queries), `c<i>.require.min|max` (number
queries; empty clears) and `c<i>.arg.<name>.source|value`. A compared value has
`c<i>.value` and, for each comparison it makes, `c<i>.is.<comparison>.compare`
and `.source|value`. A condition within a group is keyed within it:
`c0.c1.has` is the second condition of the first one's. A value typed
for an argument nothing sets yet sets it as a constant.
