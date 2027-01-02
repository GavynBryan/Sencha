# AbilityKit — Sencha's Gameplay Framework

Status: **implemented** (AbilityKit 2, 2026-10). The design record and its
deviations are `docs/plans/abilitykit-2.md`; the Workbench that authors it is
`docs/editor/ability-workbench.md`.

AbilityKit is Sencha's gameplay framework, built the data-driven ECS way:
gameplay is **authored data** (tags, attributes, effects, abilities) interpreted by
**uniform systems** over **POD components**. It keeps the concepts of Unreal's GAS
-- attributes, effects, abilities, tags, cues -- without its object hierarchy.
There is no per-actor ability object; an entity's capability is its components and
the data they name.

> AbilityKit makes ordinary gameplay authoring easy without making unusual
> mechanics difficult or impossible. It decides *when and under what conditions*
> an operation runs; the subsystem that owns the operation decides what it does.

An ability is phases with ops and transitions, run as a per-actor record. What it
does to the world goes through the authored API -- verbs, leases and queries any
subsystem or game module declares (`docs/gameplay/authored-api.md`) -- so AbilityKit
names no gun, dash, beam or time effect. Loss Function's six abilities (below) are
the minimum vocabulary, not its limit.

## Rules

### D-A — Tag registry is a resource; per-entity tags are a POD component

`GameplayTagRegistry` is a per-`World` resource. Per-entity tags are the POD
`GameplayTagContainer`: up to 32 id-sorted tags with 16-bit stack counts, where a
revoke decrements and the last stack removes.

**Capacity.** 32 tags, a POD bound that keeps the container in a chunk row. A
write of a tag new to a full container is refused, whatever writes it: the
container's writes return `GameplayTagWrite::Full` and change nothing. One
policy holds for every writer: what will not fit is refused whole, and the
refusal is counted.
- An ability start whose owned tags, with the tags its start cooldown and its
  lasting start costs give the actor, would not all fit is refused
  (`AbilityRefusal::TagsFull`). A cooldown started on commit whose tags would
  not fit fails its cost group, before anything is paid.
- A lasting effect whose granted tags would not all fit is not applied:
  `ApplyEffect` returns no entity.
- `tags.grant` is refused.
- A projection leaves its tag off and writes nothing, so the container's
  `Changed<>` does not move; it is refused again, and counted, each tick it
  would still not fit.
- A scene drops each tag past the cap and logs it, as it does each attribute
  past an entity's 16.

`AdmitGameplayTags` is the one check for several tags at once; it counts each
refusal in the World's `GameplayTagOverflow` resource
(`NoteGameplayTagOverflow`). The ability system logs once when refusals begin,
naming the first holder and tag, and once when `kGameplayTagOverflowQuietReports`
(60) ticks in a row pass without one, with the total
(`ReportGameplayTagOverflow`); a refusal is an event, so one that recurs a
moment apart, such as a periodic effect's, stays one episode. Nothing else on the entity is
affected. Stack counts saturate at 0xFFFF; a baseline stack added at
saturation never displaces a contributed one, so a revoke of the baseline never
takes a tag an effect still holds. A tag at 0xFFFF has no room for another
stack: `CanHoldAll`, and so `AdmitGameplayTags`, refuses it as it refuses a new
tag in a full container, so an effect or a start never holds a tag it gave no
stack of, and its end never takes a stack someone else gave.

Each tag's count holds a **baseline** within it: the stacks that persist.
- Scene load, editor edits, `GrantBaseline` and the `tags.grant` verb write the
  baseline; `tags.revoke` takes it back. These verbs are how level data gives
  an entity a permanent, saved tag (an unlock): authority only, at most what
  the target keeps for a revoke, and an entity with no tags gains a container
  on its first grant (`docs/gameplay/authored-api.md`). They live with the tags
  (`gameplay_tags/GameplayTagVerbs.h`) and write through `GrantBaselineTag` and
  `RevokeBaselineTag` (`gameplay_tags/BaselineGameplayTags.h`), which a game's
  own code calls for the same write: give the holder a container if it has
  none, refuse and count a tag that will not fit, grant; and take at most what
  is kept.
- Effects and abilities contribute with `Grant` and withdraw with `Revoke`,
  which never takes the baseline.
- A save writes the baseline alone, so a restore followed by the effects being
  applied again never holds a tag twice.
- A replica decoded from the wire holds contributions only.

A **projected** tag (`GameplayTagRegistry::SetProjected`) belongs to one
projection, which sets its contribution outright (`SetContribution`) from state
it owns: movement's mode and grounded tags (`docs/gameplay/movement.md`). It has
no other writer. A scene load drops a projected stack and reports it, the editor
refuses one, an effect's `granted_tags` or an ability's `owned_tags` naming one
is refused at resolve (`tag_projected`), and `tags.grant` and `tags.revoke`
refuse one.

Hierarchical membership tests take the registry resource (`IsDescendantOf`). The
heavy provenance in `CountedGameplayTagSet` (`GameplayTagSource` strings, grant
handles) is **not** carried per-entity: the `ActiveEffect` entity that granted a
tag *is* its provenance, and it owns the grant/revoke. The existing
`GameplayTagSet`/`CountedGameplayTagSet` remain available for non-ECS / world
state, but are not used as components.

### D-B — Tags carry mutual exclusion; no state machine

Mutually exclusive and composable conditions alike are tags. "Without booleans"
means `Has(State.Stunned)` instead of `bStunned`, and ability conflicts are
declarative tag relations on the ability definition, not a global active-state
enum. No HSM.

### D-C — Attributes are a POD block plus a data-driven definition table

`AttributeSet` holds up to 16 attributes, each an id, a Base (persistent; instant
effects modify it) and a Current (Base with active modifiers, recomputed each tick).
Attribute *definitions* (id, name, clamp range, default, the attributes that
bound it, its thresholds) live in an `AttributeRegistry` resource, authored as
data — so designers add attributes without engine code. `Current` is derived;
`Base` is authoritative. Only the simulation authority derives it: a client keeps
both exactly as the authority sent them ("Settling").

### D-D — Effects are entities; instant hits Base, duration folds into Current

- **Instant** effects (damage, heal) apply once to `Base` and leave no entity.
- **Duration / infinite** effects spawn an `ActiveEffect` entity referencing the
  target by `EntityId`. What is current is in "Effects" below.
- `EffectLifetimeSystem` counts effects down and ends them; `AttributeResolveSystem`
  recomputes each target's `Current` from `Base` plus all active modifiers, then
  clamps to the attribute's range and bounds. Both run on the authority only.

### D-E — An ability is phases, run as a record; no state machine object

An ability's phases, ops and transitions are data ("Ability definitions"); one pass
runs every actor's records ("Runtime"). Tags still carry exclusion: an ability's
`owned_tags` and `cancel_tags` end conflicting activations, and admission is
conditions on tags and attributes. Costs and cooldowns are effects.

### D-F — Conditions are read, occurrences are announced

Three forms by lifetime: derivable **conditions** (read when needed, e.g. Health
below a critical level, stored nowhere); durable **facts** (a tag or component);
and **occurrences** others must answer, published as authored events and handed
to subscribers at the tick's drain (`docs/gameplay/authored-api.md`). "Health ≤ 0
→ die" is an occurrence: Health declares a threshold at 0, and the settle
announces `attribute.crossed` once when a hit takes it there ("Settling"). Never
add/remove a transient flag component per frame (archetype churn).

### D-G — The world is reached through the authored API

Ops invoke verbs, hold leases and evaluate queries that their owning subsystems
declare: physics answers `physics.trace`, movement holds `movement.burst`,
animation takes `anim.hold`. A game module adds its own through the same
catalogs, and they appear in the Workbench's palette with no editor code.

### D-H — Serialize tags and attributes by name, definitions by asset path

`GameplayTagContainer` and `AttributeSet` serialize their entries by **registered
name**, resolved to ids through the registry on load (ids are registration-order
dependent, names are stable) — the same pattern as asset handles serializing as
paths. Effect/ability *definitions* serialize as asset-path handles. Active
effects and resolved `Current` values are runtime-only (omitted from schema);
persistence across save/streaming is the overlay's job, deferred. On the wire the
same holds: tags, attributes and abilities cross as their names' wire keys
("Replication").

### D-I — Input reaches abilities as ordered edges

Abilities read the tick's ordered press, release and interrupted-release edges
through the action each grant binds ("Grants and input"), the same on the
authority and in a client's predicted pass; requests reach the same admission by
name.

## Vocabulary

`Attribute`, `AttributeSet`
: A named float resource and an actor's flat block of them (Base, Current).

`Effect`, `ActiveEffect`
: A data-defined modification -- instant to Base, or a duration/infinite entity
  whose modifiers fold into Current -- with granted tags and granted abilities.

`Ability`
: An `ability.definition`: bindings, conditions, locals, costs, cooldown, phases.

`AbilityGrants`, grant entry
: What an actor may run, each grant naming an interned entry (key, ability,
  binding override).

`ActiveAbilities`, record
: An actor's running and lingering activations, each named on every machine by
  its activation identity. `ActiveAbilities` holds a handle per slot; the record and
  its locals live in the World's `AbilityActivations`, so an actor pays only for what
  it is running.

Op, lease, query
: What a phase does: invoke a verb, hold a lease while the phase lasts, evaluate a
  query into a local; plus the kit's own `set`, `commit` and `cue`.

Cue, cue presentation
: A named occurrence an ability makes, and the cosmetic verbs and leases a
  `cue.presentation` asset says present it.

`GameplayTagContainer`
: A POD per-entity tag set with stack counts.

## Frame order

All in fixed logic, after the responses of the tick, ordered with `After<>`:

1. `ActorTimeSystem` -- each actor's clock from its time leases.
2. `AbilitySystem` -- the pass ("Runtime"); on a client, its predicted pass.
3. `EffectRestoreSystem` -- a loaded entity's kept effects, on its first tick.
4. Movement's composition, then `AttributeResolveSystem` and `EffectLifetimeSystem`,
   then `EffectReactionSystem`. Where there are inventories, `InventorySystem` runs before
   `EffectLifetimeSystem`, so what a removed item was doing ends in the same tick.
5. `AbilityPresentationSystem`, where something presents.
6. After fixed logic and its event drain, before destroyed entities go:
   `SettleAttributes`, then `attribute.crossed` for each crossing ("Settling").

## Effects

What the effect runtime guarantees today (`effects/EffectSystem.h`,
`effects/ActiveEffect.h`, `effects/EffectCost.h`):

- **Content declares the vocabulary.** `gameplay.attribute_declarations` assets
  declare attributes (name, range, default, optional `min_attribute`,
  `max_attribute` and `thresholds`) and `effect.definition` assets declare
  effects (duration, period, modifiers by attribute name, granted tags by name).
  `DeclareContentVocabulary` registers tags, then attributes, then effects, each in
  asset path order, into a World's registries; every attribute is registered
  before any bound or threshold is read, so a bound may name an attribute declared
  later or in another asset. This happens in the runtime when content is
  published and in every editor document when it receives the asset stack. An effect is
  named by its asset path. A reloaded effect asset is redefined in place under the
  same id (`EffectRegistry::Define`); instances already applied keep the timing and
  tags they were applied with, while their modifiers fold from the definition as
  it is. Each instance records the definition revision it applied from, so a
  maintainer (equipment) can tell it is stale (`IsEffectInstanceCurrent`) and
  replace it. A module may still register effects and attributes in code;
  content adds to the same registries.

- **Time is whole fixed ticks.** `ApplyEffect` takes the tick it is applied on
  (`FixedSimTime`) and turns the authored seconds into ticks of that length, at
  least one. An effect counts down one tick per lifetime pass while its target is
  in an active partition, so a dormant target's effects pause rather than expire
  in its sleep. A duration of D ticks applied on tick N holds through tick N + D − 1
  and is gone for tick N + D; a period of P ticks first lands for tick N + P.
- **Storage.** Effect entities live in the persistent partition. A target that
  moves between zones keeps its effects, and its old zone detaching does not take
  them; an effect whose target is gone ends on the next lifetime pass, as does one
  whose owner is gone, whether or not a lease holds it. A definition that scales its
  target's time holds the target's clock lease from the effect's entity, so the
  clock lets go the tick after the effect ends. A `time_scale` of zero stops the target ("An actor whose time is
  stopped"); such an effect has to count its seconds in the simulation's time. An application and a restore from a save
  (`RestoreEffect`) make the entity the same way.
- **Owners, scale and removal.** `ApplyEffect` takes an optional `LeaseOwner`
  (an entity plus an opaque key), a scale that multiplies every modifier's
  magnitude, whatever its op, and an `EffectSource`: who applied it and the
  strike's point and direction. Content applies effects through `effect.apply` and
  holds them through the `effect.hold` lease (`docs/gameplay/authored-api.md`). `RemoveEffect` ends one effect,
  `RemoveEffectsOwnedBy` ends everything an owner holds, and `RemoveEffectsOn`
  ends a target's effects of one definition or of kinds a tag query matches
  (content's `effect.remove`); none may run inside a query. Whether a save keeps
  a lasting effect is the applier's `EffectKeeping` (`docs/gameplay/saves.md`,
  "Lasting effects").
- **Tags belong to the instance.** An effect records the tags it actually granted
  (up to `kEffectGrantedTagCapacity`; the registry refuses a definition granting
  more). Ending it revokes exactly those, whatever has become of the definition, and
  a tag the container could not hold is neither granted nor revoked, but counted
  (see the container's capacity under D-A).
- **The fold is canonical.** Floating-point folding depends on order, so modifiers
  fold per target in effect-definition order, then application order, never
  storage order.
- **Kinds and the application log.** An effect definition's `kinds` are tags
  that say what sort of effect it is; they are never granted. While a World holds
  an `EffectApplicationLog`, each application that changes Base records its
  source and each attribute's Base before and after, clamped. Reactions read it
  (`docs/gameplay/reactions.md`).
- **Overrides have a precedence.** A lasting effect's `override` modifier may say
  `precedence` (default 0). Of the overrides of one attribute on one target, the
  highest wins: `Frozen` at 100 holds speed at 0 over `Sprint Boots` at 10, in
  either order. At equal top precedence the later in the canonical order wins,
  as with none, and the pair is recorded once in `EffectOverrideTies`, the trace
  a dev view and an equip preview read. Instant and periodic effects write Base
  in their own modifiers' order.
- **Costs fail closed.** `CheckEffectCosts` decides whether an actor can pay several
  costs together: deltas are summed per attribute first, a Base may not go below
  zero, the attribute's minimum or its `min_attribute`'s Current (whichever is
  highest), and a missing definition, attribute set or attribute, or a cost that
  is not an Instant Add, refuses.
- **A write keeps its limits.** After all of one application's modifiers, Base is
  clamped to the attribute's range. On the authority, when the application wrote
  an attribute with a `min_attribute` or `max_attribute`, or one that bounds
  another, its target is resolved at once (a scan of the active effects), so
  Base and Current also stay within the bounding attributes' Current. A heal past
  MaxHealth is lost, not banked against the next hit in the same tick, and a
  lowered MaxHealth counts for the next hit too. A Base that would become NaN is
  refused and counted (`RefusedNanAttributeWrites`). A periodic effect's pulses
  land after the lifetime pass has ended what expired, in application order.

## Settling

`SettleAttributes` (`effects/AttributeSettle.h`) runs once a tick, after fixed
logic and its event drain and before destroyed entities go. It is the one point
where attribute values are final for the tick:

- **Limits.** On the authority, every target whose effects began, ended or
  pulsed since its last resolve is resolved again, so an expiry meets its bounds
  the tick it happens. A direct `SetBase` meets them at the next tick's resolve.
  A bounded attribute's limits are its range and the Current of the attributes
  named by its declaration's `min_attribute` and `max_attribute`
  (`"max_attribute": "MaxHealth"` on Health). Lowering the maximum takes Health
  down with it for good; raising it again does not give the difference back.
  The attribute's own range holds over its bounds: a negative MaxHealth takes
  Health to its minimum, not below. Bounds that would bound themselves, directly
  or through others, are refused when declared, as is a bound naming an
  attribute nothing declares; a declaration that names no bounds or thresholds
  leaves those another file declared.
- **Thresholds.** An attribute may declare `"thresholds": [0, 25]` (or
  `AttributeRegistry::SetThresholds` in code), kept sorted and without repeats.
  The settle compares the Current of every attribute set in the active
  partitions that holds such an attribute against its value at the last settle,
  and reports a crossing when it falls from above a threshold to it or below, or
  rises from it or below to above. One change past several thresholds reports
  each, in the order it passed them. A value first seen is taken as it is, with
  no crossing, unless an effect touched the entity first, which records every
  watched attribute it holds; a dormant entity is compared again when it wakes.
  A value that goes down and back up within one tick crosses nothing, and one
  that is not a finite number is no reading.
- **`attribute.crossed`.** Each crossing is announced at the entity as `attribute.crossed` with `attribute`, `threshold`,
  `before`, `after`, `direction` (`fell` or `rose`) and `instigator`: whoever
  applied the tick's latest instant or periodic effect whose modifiers moved its
  Base that way, before any limit, empty when only a lasting effect, an expiry or a direct write did.
  Subscribers hear it at the next tick's drain; one that must end an entity does
  so in its callback. When the event queue refuses one, the
  crossing is reported again at the next settle.
- **Clients.** Only the authority resolves attributes and runs effect lifetimes.
  A client keeps Base and Current as the last snapshot said, compares them at its
  own settle, and announces crossings to its own subscribers; responses run on the
  authority alone.

## Ability definitions

An ability is content: an `ability.definition` data asset
(`abilities/AbilityDefinitionData.h`). Its full format and semantics are
`docs/plans/abilitykit-2.md` §3–§5 and §16; the normative example is
`test/fixtures/abilities/assets/abilities/charge_release.sdata`. In brief:

- **Activation, continuation, cancellation.** Three keyed condition lists: what
  must hold to start, what must keep holding, and what ends a running activation.
  A `target_lost` condition holds once the entity an `entity` or `hit` local named
  has ended; as a `cancel_on` entry it ends the activation `TargetLost`.
  `"compare": { "of": <value>, "at_least": <value> }` sets any port, local or
  parameter against another or a constant, and a `query` condition may carry a
  comparison of its answer. What a condition means is shared with responses
  (`docs/gameplay/authored-api.md`, "Values and conditions").
- **Phases.** Each has `enter` ops, an optional `while` pulse (`every` ticks),
  `hold` leases acquired on entry and released on exit, `exit` ops (run on a
  transition, never on a cancel), `present` cues, phase-scoped `continue`
  conditions and ordered `then` transitions (`on: release`, `on: timeout`,
  `on: complete`, or immediate; `to` a phase or `end`). `complete` waits until
  every hold of the phase that can finish on its own has (a lease whose
  definition `Completes`, as a timed `movement.burst` or a `movement.tether` does);
  a phase that holds none is `complete_unheld`. A hold with `"scope": "activation"`
  is kept past its phase and let go when the activation ends; it counts toward
  `complete` only in the phase that declares it.
- **Attributes as numbers.** A condition reads an attribute of the actor
  (`"attribute": { "name": "Health", "above": 0 }`); an op that needs one as a
  number queries `attribute.value` into a local, so a value an effect sets, such
  as a worn mode's spread, reaches a verb's argument.
- **Ops.** `invoke` a verb, `query` into a local, `set` a local, `commit` cost
  groups, emit a `cue`, or (in `hold`) a `lease`. Each may carry a `when` guard.
  An `invoke` in `while` may say `every_pulses`: it runs on the first pulse and on each so many after it, for what
  costs too much to do as often as the rest.
  Arguments come from a constant (the verb-binding forms: `const`, `tag`, `data`,
  `asset`, `entity`), a `port` (`actor`, `instigator`, `aim.origin`,
  `aim.start`, `aim.direction`, `phase.progress`, `phase.ticks`, `pulse`, `time.scale`,
  `source`, and `target` inside an op with `targets`), a `local` (on a hit with a
  `field`: `entity`, `point`, `normal`, or `up`, which way is up there), or a `param`. `source` is the entity the activation's grant came from (below);
  like `target` and entity locals, it may be dead or absent, so an operation
  that needs a component on it needs an `entity` guard.
  An unguarded op that acts on a component of `actor` asks it of whoever runs the ability:
  `AbilityDefinition::ActorComponents` names each, so an editor can say what an actor lacks before it is run.
  `aim.start` is where a shot of the actor's sets out: `aim.origin`, or past an opening of a link that the
  actor is not through, the place beyond it (`docs/zone/links.md`, "Which side a shot starts on"). A cue for the flash
  or the sound of a shot goes there. An argument that finds that place itself, a `held vector3` in the
  [vocabulary](../reference/vocabulary.md), is given `aim.origin`: `aim.start`, or a local that any `set` takes from it, would
  go through an opening twice there and is refused (`past_openings_twice`). It is read once, as its op runs. A lease that is
  given it, such as an `audio.loop` at a `point`, stays at that place and does not follow the gun. What a cue there shows
  falls the way of the side the muzzle is on.
- **Which way things fall at a place.** A hit local, and a `vec3` local that a `set` takes from `aim.start`, from a hit's
  `point` or from another such local, keeps which way something falls there with the place, as it was when the place was found. A
  cue at it, in this phase or a later one, shows what it shows falling that way. For a hit it is what the query answers as `up`.
  `physics.trace` answers it for whoever holds the origin, changed by every opening between them and the hit, so sparks past a
  link that carries gravity fall as things do there. On the actor's own side it is the actor's own frame to the bit. A trace
  that ignores nobody has nobody holding its origin and answers none. A game's
  query that fills a hit may answer an `up` too (a `vector3`). For one that does not, and at any other place, what a cue shows
  falls as the actor does.
- **Where a cue is.** A cue's `at` is a place: `aim.origin`, `aim.start`, a `vec3` local, a hit's `point`, or a constant.
  It may be a whole hit, which gives the cue the hit's normal and entity too. A direction (`aim.direction`, a hit's
  `normal` or `up`) is refused (`local_type`). Without an `at` or `targets` a cue has only its actor: its `point` is
  (0, 0, 0), so what presents it goes by `actor`.
- **A cue at each of a list.** A `cue` with `targets`, an `entities` local, is given once for each entity in it, and its
  `when` is asked of each:

  ```json
  { "key": "o_near", "op": "query", "query": "physics.overlap", "into": "l_near",
    "arguments": { "position": { "port": "aim.origin" }, "radius": { "const": 4.0 }, "ignore": { "port": "actor" } } },
  { "key": "o_spark", "op": "cue", "cue": "cue.spark", "targets": "l_near" }
  ```

  Without an `at` each is at its target: at the point whoever looks for the target has to see, which is also what an enemy
  aims at (`SightTarget`, `SightTargetPointOf`), or at the entity's position where it has none. It falls the way the target
  does. With an `at` they are all at that place, and fall as any other cue there. Either way the presentation's `target` is
  the entity. What a hit may kill is best shown at `point`: an operation on `target` finds nobody once it has ended.

  A cue is given at every target that was there as its list of ops (`enter`, a pulse or `exit`) began, or as a query of that
  list found it. One that an op in between has ended has its cue where it stood then: most of what ends an entity waits for
  the end of the tick (`docs/ecs/entity-destruction.md`), but `inventory.take` does not. One that was gone before is skipped.
- **Cues of a pulse.** The pulse of a phase gives up to `kAbilityPulseCueCapacity` (4) cues, each with a condition and a
  place of its own; a fifth is refused (`capacity`). A cue with `targets` is none of them. Each one costs every record
  its place in memory and every pulse its bits on the wire. Four is enough because a cue is needed only where the place
  or the condition differs: a shot has a muzzle, a breech, a path and an impact, and the light, the smoke and the sound
  at one of them are one cue that several entries present.
- **Parameters.** Declared and given as every definition's are
  (`docs/gameplay/authored-api.md`, "Parameters"). Up to eight
  (`kAbilityParameterCapacity`; a ninth is refused at declaration), each a `number`, a `string` or a `tag` (`type`, `number` when left
  out): `[ { "key", "type", "default" } ]` for a number, `"default_text"` for a
  string or tag. Each grant may set them. A `{ "param": key }` value reads the
  grant's, else the default, and must fit the field it feeds as a constant would:
  a string parameter feeds a string argument, a tag parameter a tag argument. A
  tag condition may name tag parameters beside its tags, in `all_params` (the actor
  must carry the tag) and `none_params` (it must not). A tag parameter left unset,
  with no default, asks nothing, so one ability can serve a
  grant that needs an unlock and one that does not. Parameters are per grant,
  the same for every instance of what grants the ability. A value that varies per
  instance belongs on the source, read through `source`.
- **Locals.** Up to eight slots of typed values for one activation (`bool`, `int`,
  `float`, `vec3`, `entity`; `hit` and `entities` take two; one `entities` local).
- **Costs and cooldown.** Cost groups paid at start or by a `commit`, once or per
  pulse; a cooldown effect started on start, on a group's commit, or on end. A
  group's `effects` are Instant Add costs taken from its `target`: the `actor`
  (the default) or the grant's `source`, as a clip lives on its weapon. Its
  `resources` are paid through registered cost providers:
  `{ "key", "provider", "arguments" }`, the arguments in the provider's schema
  and from the same values an op takes.

Every element carries a stable key. Compiling happens in two stages, both
reporting `AbilityDiagnostic {Severity, Code, ElementKey, Path, Message}`:

1. `CompileAbilityDeclaration` reads the document with no World: field names,
   key uniqueness per kind, references between elements, reachability
   (`unreachable`, a warning), `no_exit`, `zero_time_cycle` over immediate and
   release transitions (a release stays true once it has happened, so a loop
   through one repeats within the tick), cost and commit placement (`commit_repeat`, `commit_twice`,
   `cost_shape`), guards on values that may be empty or stale
   (`unguarded_maybe_empty`, `unguarded_recipient`; a guard counts as the op's
   `when` or a child of a top-level `all`) and capacities
   (`abilities/AbilityCapacity.h`). Loading refuses a document with an error.
2. Declaring it into a World resolves names: tags, attributes, effects, actions,
   verbs, queries, leases and component identities. It also numbers the cues of each phase's pulse,
   and so refuses one too many.

## Grants and input

An actor runs only what it is granted. Its `AbilityGrants` row names a list in
the World's `AbilityGrantLists` (`docs/ecs/row-lists.md`), so an actor is stored
by how many grants it holds; the row keeps the count and the next id. It holds at
most `kAbilityGrantCapacity` (64); its owner is sent a list declared at the same
most ("Replication"); the grant past that is refused and reported as below. Code reads
grants with `AbilityGrantsOf` and changes them with `GrantAbility`,
`RevokeAbilityGrant` and `SetAbilityGrants`; scenes, snapshots and Kyusu hold them
by value as an `AbilityGrantList`. Each grant is an ability, a kind (authored on the actor, held by an effect, made by a
request, or transient: made for one requested activation) and an entry in the
World's `AbilityGrantEntries`. An entry is the grant's stable key, its binding
override and its parameters; its effective binding is the
ability's `input_default` with every field the grant states replacing the
ability's, resolved against the action vocabulary input publishes
(`InputActionVocabulary`). The same ability is bound to different actions on two
pawns by two grants, never by a copy. Grant ids are minted per actor and never
reused, so revoking one grant ends exactly the activations it started. Scenes
and saves keep authored grants and those `ability.grant` made, by key, ability
asset and override (`abilities/AbilityGrantsSerializer.h`), and load each as
what it was: a requested grant is written with `"kind": "request"` and its
`source` as a persistent id, so `ability.revoke` takes it after a restore as
before and its activations find their source again. A grant an effect holds
comes back with its effect; an ability a scene names before anything declared
it keeps its name. A requested grant whose ability nothing defines and no
mounted content root has any more, because its asset was deleted after the
save, is dropped as it loads, with one warning naming the grant, the ability
and the entity; the entity's other grants load as they were. Every content root
is mounted before a World loads anything, so the asset registry knows by then
which assets there are, and an ability declared later still has its asset. An
authored grant is never dropped: the scene is current content.

A lasting effect may hold grants too: an `effect.definition`'s
`granted_abilities` lists grant entries in the same form (`key`, `ability` as
`{ "data": ... }`, optional `binding`), which is how an equipped weapon is an
Infinite effect granting its abilities. The pass grants them to the effect's target
the tick after the effect applies and revokes them the tick after it ends
(`AbilityEffectGrants`), so the activations they started end `GrantRevoked` on
every machine on the same tick. One applied instance may grant through entries
of its own in place of its definition's, entry for entry
(`AbilityEffectGrants::SetInstance`): an equipped item's slot binding and
parameters (`docs/gameplay/equipment.md`, "Worn grant entries"); they are kept,
sorted by instance, until the instance ends. Ended effects give their grants back before new
ones are granted, so an actor whose table is full swaps one effect's grants for
another's on one pass. Applying an effect reserves room for its grants
(`AbilityGrantReservations`): `ApplyEffect` refuses a lasting effect whose grants
would not fit beside the target's live grants and outstanding reservations, an
ended effect's grant counting as free. A refused application returns no effect
entity, so `effect.hold` refuses its lease. The pass consumes the reservation
when it grants. Grants stay deferred to the pass; the reservation only makes room
certain. AbilityKit reaches `ApplyEffect` through the World's
`EffectApplicationAdmission`, so effects know nothing of grants. A request's
grant (`ability.grant`) is refused rather than take room a reservation holds,
and the reservations are bounded by the room they hold: at most
`kAbilityGrantCapacity` per target. Only a grant nothing reserved, one whose
room a later grant took, can still find none: it is retried every pass and
traced once (`GrantRefused`, with the refusal).

A grant entry may set its ability's parameters:
`"parameters": [ { "key": "power", "value": 14 }, { "key": "mode", "text": "pierce" } ]`
(`value` for a number, `text` for a string or a tag's name), in a scene's grants
and in an effect's `granted_abilities`. One of the wrong kind is reported as an
undeclared one is (below), and the default stands; a tag name this World does not
declare is reported too, and that tag reads as unset. They are part of the entry's content, so two
entries that differ only in a parameter are two entries on every machine. A
parameter the ability does not declare is reported when the bindings are
resolved, as an unknown action is, and the default stands. An entry crosses the
wire as one key: its stable key, binding and parameters written as text in a
fixed field order, numbers in shortest round-trip form and text as written, then hashed, so every
machine of one protocol computes the same key. Two entries of one ability with
the same key would be one entry on the wire, so the second is refused
(`AbilityGrantEntryRefusal::WireKeyTaken`); machines declaring the same content
in the same order refuse the same one. The World's entry table never shrinks:
every distinct key, binding and parameter set is kept for the World's life, up
to 65,535 entries, past which an entry is refused
(`AbilityGrantEntryRefusal::Full`). `Intern` says which, and each refusal names
its own reason (`AbilityGrantEntryRefusalText`).

Each grant names its **source**: the entity its activations read through the
`source` port. An effect's grant has the effect's `LeaseOwner` entity (an
equipped item, for instance), a request's grant the `source` it was asked with,
and an authored grant none. The source is a `PersistableRef`, read through
`ResolvePersistableRef`; `ability.grant` gives its source a persistent id
(`MakePersistableRef`), so the grant follows the source through a restream and
a save. The effect entity holding a grant (`Holder`) is the
authority's alone. `HasLiveActivationFrom(world, actor, source)` says whether
anything that source supplied is still running; like `IsAbilityLive`, it reads
the World's `AbilityActivations`.

An actor with grants carries `ActiveAbilities`, `ActorTime` and a
tag container, by derivation. It must also carry an `InputActionSourceRef` to read
input at all.

The pass walks the tick's ordered input edges (`docs/gameplay/input.md`, "Edges"):

- **Press A.** First, a running toggle started by A ends its hold (the press is
  its release). Otherwise the grants bound to A whose context matches are taken in
  priority order. A context naming a tag this World has not registered binds
  nothing until the tag exists: an unreadable context refuses, never admits. Two exclusive bindings at the top priority start nothing
  (`BindingAmbiguous`). The top exclusive binding runs admission: admitted, it
  starts and consumes the press; refused, the press is consumed (`Blocked`) unless
  the binding says `when_blocked: fall_through`, which lets the next priority try.
  Observe bindings start whenever admitted and never consume.
- **Release A.** Reaches only the running activations A started, whatever the
  bindings say now. A `press_release` activation sees it as `on: release`; a
  `press` one ignores it; a `toggle` ignores a key coming up.
- **Interrupted release A.** Ends those activations `InputInterrupted`, unless the
  binding says `on_interrupt: release`.

### A press that waits

A press nothing could answer is gone, unless a binding says `buffer_ticks`: how many ticks after a press it still
listens for it (0 unless authored, 60 at most). A shot pressed three ticks before its cooldown ends is then fired as the
cooldown ends, instead of being lost.

- **The press waits, not the ability.** Every tick, before the tick's own edges, a waiting press is offered again by the
  rules above, in priority order, to each exclusive binding that still listens for one that old. So it starts whatever
  would answer it now: change mode while it waits and the new mode's ability may take it. A binding that no longer
  listens still blocks the ones below it if it is `when_blocked: consume`.
- **One press for each action.** A newer press of the action replaces the one waiting, so mashing never queues more than
  one start. Four actions can have one each (`kAbilityPressBufferCapacity`); a fifth forgets the oldest, traced as
  `PressForgotten`.
- **What happened to the key meanwhile happened.** If it came up again, the started activation is told of the release at
  once: a tap that waited is a tap. An interrupted release, or a change of input source, forgets the press.
- **Observers never wait.** They hear every press at once, so `buffer_ticks` on an `observe` binding is an error, and one a
  grant or a worn item makes an observer keeps none. An
  observer that counts how long a key is held counts from the press, whenever the shot beside it went out.
- **It is named by its press,** not by the tick it started on, so a client's guess and the authority's start are the same
  activation though a tick apart. The client's guess is judged once the authority has run the last tick it could have
  started on (`AbilityPredictionJournal::Track`). Its discrete cues are told apart by their tick too, so one whose start
  the authority held back is shown to its owner twice, as before.

Waiting presses are in the actor's `AbilityPressBuffer`, added with its first one. They are each machine's own: not
replicated and not saved. The window is in simulation ticks, the player's time, whatever clock the actor is on.

`ability.activate`, `ability.cancel`, `ability.grant` and `ability.revoke` reach
the same admission by name, through `AbilityRequestQueue`. Every request a tick makes is
heard: the queue drains each pass, so it holds one tick's asks. Only requests
waiting on a dormant actor carry over, and those are capped. An activation request
runs through the grant of that ability with the highest effective priority (bound
to an action or not), and of two at that priority the one granted first. Its
optional `source` takes only a grant that source supplied. `ability.grant` takes
the same optional `source`.

A cancel request that names no ability ends every one the actor runs.

The starts a pass turned away are in the World's `AbilityRequestRefusals`, each with
its actor, ability and `AbilityRefusal`, until the next pass begins. An asker that
runs before the ability pass reads there what became of last tick's requests.

A request of kind `ActivateEntry` starts a grant entry the actor is not
granted, from a `source`: what a menu's "use" does with an item's ability. The
pass grants the entry as `Transient` and starts it, with the same admission,
source and parameter rules as any grant. It is refused when its source has gone
(`NotGranted`) or when the room left beside the effect reservations is none
(`Capacity`). A refused start takes the grant back at once. Once its activation
has ended, the next pass's sweep takes it back, so the grant table never shifts
under a pass that is walking it: the grant outlives its activation by at most
one tick.

### An actor whose time is stopped

`IsActorStopped` (`time/ActorTimeSystem.h`) says that something holds its clock at zero. Until it runs again:

- it starts no ability (`AbilityRefusal::Stopped`), and phases on its clock wait. A release still reaches what it
  runs, so whatever stops it cancels what should not go on (`ability.cancel` with no ability);
- it does not move, animate, follow its route or turn its body (`docs/gameplay/movement.md`, "Dilated characters");
- an agent decides nothing and does not turn its look, while a player's look follows their input;
- in a driving seat it lets the vehicle go, with the handbrake on.

Its health, tags, effects in the simulation's time and what others do to it go on.

## Runtime

`AbilitySystem` runs once per fixed tick where the simulation is authoritative,
after input resolution and the peer command feed and after the actor clock
advances, in five steps over every actor with grants:

1. **Sweep:** the definition still current, the grant still held, the input source
   unchanged (`InputLost`), continuation and phase `continue` conditions
   (`ContinuationFailed`), `cancel_on` (`CancelTriggered`, or `TargetLost` for a
   `target_lost` entry).
2. **Input:** the edges above.
3. **Requests:** the queue, in order.
4. **Advance:** pulses that fell due, then timeouts, completions and condition
   transitions. A completion is seen the tick after the hold finished, since the
   movement systems that step the hold run after the pass.
5. **Linger:** ended records past `ability.present_linger_ticks` are freed.

Every start runs to quiescence before the next edge: enter the phase (acquire its
holds, run its `enter` ops, the first pulse), then take the first transition whose
trigger and guard hold, run the old phase's `exit` ops and release its holds, enter
the next, and so on until it waits or ends. More than `ability.step_budget`
transitions in one tick ends it `StepBudget`. So three presses of an instant
ability in one tick are three activations. An activation's key is the command
tick, the ability, and the press's place in the tick's edges (or the request's
place in the queue): two machines that admit differently still name the same
press the same way. `AbilityActivationIdentity` folds the key, with the ability by
its wire key, and the grant it ran through into the one number every machine names
the activation by: the `LeaseKeys` of its leases and of its presentation, and its
cue entries, are made from it. Two grants of one ability observing one press are two
activations; grant ids reach the owner verbatim, so a guess names its activation
as the authority does. The record's
`Sequence` is only this machine's start order.

**Admission** checks the definition, the activation conditions, `instances`, the
four live records, and that the start costs and an `on_start` cooldown can be
paid. A record takes a free slot or evicts the oldest lingering one; with neither,
the start is refused `Capacity`. **End** is the only exit and is idempotent: holds are released newest first,
owned tags revoked, an `on_end` cooldown started, exit ops never run; the record
lingers for presentation with its reason and the element behind it.

**Commit** pays cost groups atomically: every check (definitions, Instant Add
shape, attribute floors summed per target and attribute, each provider's batch,
the cooldown's tag room) passes before anything applies, or nothing applies and
the activation ends `CommitFailed` (unless the op says `on_fail: continue`).
Every row of one provider across the committed groups goes to its `Check` in one
call, so two groups each taking an arrow check for two. Applying runs the effect
costs, then each provider's `Apply` in the order the definition first names it.
A provider (`abilities/AbilityCostProviders.h`) is declared into the World's
`AbilityCostProviderCatalog` through a registration scope, with an argument
schema, a pure `Check` over its rows and an `Apply` that cannot fail after a
passing check and changes no archetype. An ability naming one the catalog lacks
is refused at declaration (`provider_unknown`). A resource has one owning
provider. Another provider reaches it only by spending through it: it declares
`SpendsThrough` (the owner's name) and a pure `Translate` in place of `Check` and
`Apply`, and each of its rows becomes, once, a row of the owner's batch. Every
row that reaches a resource in one commit is therefore checked as one spend, the
apply spends exactly the rows checked, and no batch applies unless every batch
passed. A translation that names nothing to spend fails its row's group. A
translation leading to another translating provider is refused. A start's
commit reads the same values admission checked, through the grant being
admitted (its source and parameters); a start that still cannot pay ends
`CommitFailed` rather than run unpaid. A `once` group already paid is a traced
no-op. A cooldown of D ticks started on tick N blocks ticks N … N+D−1 and admits on
N+D.

**Ops** run against the dispatchers the host gives the kit (`AbilityHost`): an
`invoke` or a hold through `VerbDispatcher` with the actor as producer and the
activation's instigator; a hold's owner is the actor and a key of the record and
the op, so a provider ends exactly it. A refused `invoke` goes on to the next op
unless it says `on_fail: end`; then the activation ends `InvokeRefused`, as a
refused hold ends it `LeaseRefused`. A client that skips an invoke it does not
predict never ends the activation for it.

Put an `on_fail: end` invoke **before** the commit that pays for it. A rifle's
shot, for example, is `projectile.launch` with `on_fail: end`, then the commit,
then its noise and cues: a launch the projectile pool refuses then pays nothing
and starts no cooldown, and nothing after it plays. The other order pays and then
ends with nothing to show for it, so the ability data warns `refused_after_commit`
when an `on_fail: end` invoke follows a commit in the same op list. This order
is safe only when the commit cannot fail once the invoke has gone through, that
is, when admission already checked everything the commit pays (the rifle pays
only a cooldown). A cost admission does not check, such as ammunition, can still
refuse after the shot has left, and then the shot was free; such an ability
keeps the commit first and leaves its invoke to go on when refused.

A `query` writes its local, or empties it
when the query has no answer. Guards are evaluated at the op; a stale entity skips
the op closed. Phases measure time on the actor's clock unless they say
`simulation`.

`AbilityTrace` records starts, refusals with their reason and failing condition,
transitions, ends, skipped ops, operation admissions, cues, ambiguous and blocked
presses. A warm pass allocates nothing.

## Animation

Abilities ask animation for things through the same door every producer uses:
`anim.hold` (a Held request for as long as the phase lasts) and `anim.request`
reach `RequestAnimation`, which the authority issues and a predicting client
guesses (`docs/gameplay/animation.md`, "Requests"). Reactions only a viewer needs
go through `anim.present` from a cue presentation, onto rig layers declared
`presentation` ("Presentation layers"). Animation plays on the actor's clock: a
dilated actor's content advances at its scale and re-anchors when the scale
changes.

## Presentation

An ability says what it shows by naming cues; a `cue.presentation` asset says how
each cue is shown. The ability's simulation never runs a presentation, and a
presentation can never change the simulation: the library keeps only
cosmetic-scope operations (`scope_mismatch` otherwise), `once` entries must be
verbs and `sustain` entries leases. Bindings read the ports `actor`, `target`,
`point`, `normal`, `seed`, `count` and `strength`, which is how hard it happened from 0 to 1 and 1 for
whatever an ability does. `CuePresenter` runs a cue's presentation, for abilities and for anything else that
has one, such as a [fluid's splash](../physics/fluid-volumes.md#what-it-shows-of-what-moves-in-it). Several assets may present the same cue;
their entries run in path order.

`by_surface` is a list of rows, each a `surface` tag and its own `once`; the first that answers to what the cue happened on
runs, besides the entry's `once` ([footsteps-and-impacts.md](../audio/footsteps-and-impacts.md)). An occurrence may say its
surface, as a footfall does. For one that does not, the presenting machine casts a ray 0.2 m long through the
occurrence's point along its normal, past triggers, and only for a cue that has rows. So the surface is never sent, and one that has moved
away is answered by the row for any surface.

Three channels carry what happened, all in replicated state:

- **Discrete cues** — a `cue` op outside a pulse, and one with `targets` anywhere, appends to the actor's
  `AbilityCueLog`, a ring of sixteen entries with a u16 serial, the activation, the op, the tick and the place (a hit's
  point and normal, or a vector). Sixteen are two full lists of targets, or one beside eight other cues; past them the
  oldest goes first and is counted in `Overwritten`. What a hit struck is left out: a shot that was mispredicted would
  be shown twice (`docs/deferred.md`, "What a discrete cue at a hit struck"). An op run over a target list makes one
  entry per target. An entry keeps the target's `NetEntityId` (`TargetName`) beside its `Target`, as it was when the cue
  was made. A guess is matched by that name, so it is matched also where the target has ended by the time the
  authority's entry arrives. A target that is not replicated is known only on the machine that made the cue, and arrives
  as none. An entry carries its ordinal among the op's entries that tick with the same target, those without one
  together, counted by the pass rather than read back from the ring. It keeps which way things fell where it was made,
  as the actor, a shot or the target it is at did, and what presents it falls by that on every machine
  ([particles/runtime.md](../particles/runtime.md), "Which way they fall"). Code that appends one gives that frame
  beside the entry (`AppendAbilityCue`, `AppendSourcedCue`), and one set in the entry asserts.
- **Pulse cues** — a `cue` op without `targets` in a pulse list writes no log entry, so an automatic weapon costs none.
  The record keeps, for each cue of the pulse (`AbilityRecord::PulseCues`), where it was last given, with the normal and
  the entity where that is a hit, which way things fall there, and in how many pulses of the phase it was given. What it
  struck is named on the machines that ran the pulse, and to the others only if it is replicated. One whose `when`
  fails, or that the pulse never reached, is not counted. One given before an op that ended the activation in the same
  pulse is. Pulses between two snapshots are shown as one occurrence, at the place of the last; those of a cue with
  `targets` are in the log and are each shown.
- **Sustained presentation** — a phase's `present` entries are held as leases while
  that phase is live, and released when it ends or the record goes. They read the place of the pulse cue given last
  (`AbilityPulseCues::LatestCue`), in this phase or in one before it. A held lease
  that declares an update step (`SENCHA_UPDATES`) is given new arguments whenever
  what its binding reads of that cue comes out
  different from what it was last given, so a beam's end follows the hit without
  starting again. A lease that declares none, such as `vfx.attach`, keeps the
  arguments it was acquired with until the phase changes.
  A `present` entry's own cue, shown once as the phase begins, falls as the actor did
  when it entered the phase (`PhaseGravityFrame`). That is kept apart from a pulse's, since the actor may turn over in the phase
  and one snapshot may tell of both. What is held falls as what it is attached to does.

`AbilityPresentationSystem` runs only where something presents (`AbilityHost::
Presents`, set when the engine renders). It keeps a machine-local
`AbilityPresentationState` per actor, never replicated or journaled. The first
time it sees an actor it takes what the actor already shows as presented, except
discrete cues younger than `kAbilityCueWindowTicks`, so a late joiner neither
replays an old fight nor misses the shot that was just fired. After that it
presents each new log entry once, each cue of a record's pulses as one occurrence with
`count`, the pulses that gave it since the last look (at most `kAbilityPulsesPerOccurrence`), and holds or releases a record's
sustained leases as its phase changes. It holds them through `PresentedHolds`, as the
holds of the authority's content are on every other machine: there is no limit on how
many a phase presents, and one on an entity that is not here is taken once it is. An actor with no record, none shown
before and no new cue is only read, so its chunk is not marked as written. A log overrun is counted in
`Overwritten`, and the cues lost to it are not presented.

## Replication

What presents an ability travels to every machine that sees the actor:
`ActiveAbilities` and `AbilityCueLog` have codecs (`ActiveAbilitiesWire.h`,
`AbilityCueLogWire.h`). A record sends its activation key, state, phase and its
clock, end reason and element, and its pulse cues, and the receiver computes
its identity from the key and the grant's id; the grant itself, leases, owned tags,
the trigger and the number of pulses stay with the authority. Ids cross by name: an
ability by `AbilityRegistry::WireKey` (its path's `NameWireKey`), a tag by
`WireTag`, an entity as a wire entity. Each record is split into runs by how often
they change, so a pulse resends only how often its cues were given and where, and a hit is sent at
`kAbilityHitPointBits` and `kAbilityHitNormalBits` (about three centimetres and a
degree). The pulse cues are three lists of one element a record: the counts and points, what was struck, and the gravity
frames. A pulse with one cue costs 116 bits and each further cue 48, with 32 more where a third or fourth was given. A
cue the phase does not have or a pulse did not give costs nothing, and a frame is sent only when it changes. The log is
one list, an element an entry with its gravity frame. A new cue costs 455 bits, and 128 more where its slot of the ring
last fell another way. A list that has not changed costs one bit in each change of its component, and two or three bytes
when the actor is first sent. The first frame sent costs 18 bytes and each further one of the record 16
(`docs/plans/networking.md`, section 7.5). A receiving machine gets the cue log and presentation state with the records
(`ActiveAbilities` derives both), and presents them with the same `AbilityPresentationSystem` and the same first-sight
rule.

The actor's own state goes to its owner, who predicts with it: `AbilityGrants`
(a replicated list in grant order, `docs/plans/networking.md` 6.2, at most
`kAbilityGrantCapacity`: the owner is sent the count and about 24 B a grant, a
changed grant resends that grant alone, and revoking one from the middle resends
the grants after it; each grant's ability by wire key and its entry by the `NameWireKey` of the entry's
key and binding together, found in the owner's own interned entries, so two grants
of one ability under one key and bound apart stay apart; a grant whose entry the
owner has not interned is held but bound to no input, and a table refuses to
intern a second entry of one ability with the same wire key; each grant's source
as a wire entity), `AttributeSet` (a replicated list of its attributes by name,
each a key, base and current value, so a value changing resends that value
alone) and `GameplayTagContainer` (a replicated list of its tags by wire key
with their stack counts, so a tag gaining a stack resends its count alone).
Both lists are written in wire-key order, not in the container's id order:
ids are each World's registration order, so only the wire key gives two
machines the same order for the same tags, which a receiver needs to stage its
own image under the authority's. Tags declared `replicate_to_all` in a
`gameplay.tag_declarations` asset (or marked by `SetReplicatedToAll`) go to every
machine instead, in a second list without their stack counts: what other
players' presentation reads, such as `Weapon.Firing`. It holds as many tags as
a container can, so none is ever dropped, and an actor showing a few tags
costs a peer those few. Both stay fixed rows of 32 tags and 16 attributes; the
wire follows `GameplayTagContainer::Capacity` and `AttributeSet::Capacity`.
`ActorTimeLeases` go to everyone, so a remote machine animates a dilated actor at
its scale; each machine runs the actor clock from them.

The loss bounds, each pinned by `test/runtime/AbilityReplicationTests.cpp`:

- a record that began and ended between publishes still presents, through its
  linger (`LingerTicks`, four publishes at the defaults);
- a record's last pulses are lost only if every publish of its linger is;
- a phase's last pulses are kept until a pulse of another phase gives a cue. What was not shown by then is lost, on the
  authority too where one tick runs both pulses;
- a discrete cue is lost only if sixteen newer ones are logged before a publish
  that carries it arrives;
- an older state applied after a newer one presents nothing again, and a log's
  serial wraps without losing order.

A cue at each of a full list of eight costs a peer 2,818 bits (353 B) a pulse, and an actor whose log is full 694 B as a
peer is first sent it. The whole of the log is sent to one who joins late, though they are shown only what is recent.

At the default cadence, with its aim sweeping so every pulse lands somewhere new,
a firing actor costs a peer 1,570 B/s in all and a moving one 1,080 B/s
(`CueBandwidthPerFiringActorIsMeasured` fails above 1,730 and 1,150). Firing adds
490 B/s, which the test reports without bounding. That difference was 340 B/s
when a snapshot named every component an entity carries; it rose only because the
components firing changes (chiefly `ActiveAbilities`) are no longer named by the
moving actor as well, while both totals fell
(`docs/plans/evidence/replicated-lists/results.md`).

## Prediction

A client runs the ability pass for the pawn it predicts, on that pawn's command
timeline, as a guess (`AbilityPass` predicting): only the records it started
(`AbilityRecord::Predicted`), only the operations its ability's `prediction` level
allows — none at `none`; `Presentation` operations, cues and present entries at
`presentation`; `Simulation` operations too at `simulation`; `AuthorityOnly`
operations never — and a commit that validates against the replicated attributes
but pays nothing, starts no cooldown and changes no owned tag. Requests and
effect-held grants stay with the authority.

The guesses sit beside the authority's records, never over them. `ActiveAbilities`
holds the authority's six records, which the codec sends and a snapshot rewrites,
then `kAbilityGuessCapacity` slots for guesses, one per activation the authority can
hold live, so a client can guess every start the authority admits. A slot's activation
is freed when its record is; `ActiveAbilities` is replicated, so it may carry no
lifecycle hooks, and each pass collects any activation whose owner is gone or no
longer names it. Freed activations are kept for the next start, up to the larger of
64 and a quarter of those live.
`AbilityPredictionJournal` (a `PredictionJournal`) takes each guess as it starts
and puts the guesses back after each snapshot. A guess the journal has no room
for is not made (`PredictionFull`): with sixteen undecided, the client waits for
the authority's word, and its input still reaches the authority as always. A client's pass changes only its guesses (`AbilityPass::Runs`): input,
`cancel_tags` and requests leave the authority's records as they arrived. A guess the authority
also started keeps running here, with the cues of the authority's extra pulses added; one it
ended ends here with the authority's reason; one it never started, once it has run
that command, ends `AuthorityDenied`, letting go of what it held. Cues of its pulses that only the authority gave are
taken from the authority's record, with their places, and shown late. An authority
record beside a guess for the same activation is shadowed: not counted for
admission, not run and not presented (`IsAbilityRecordShadowed`), and an ended
guess stays until the authority's copy stops running.

The owner presents its guesses at once: discrete cues go to its machine-local `AbilityPredictedCues`, never the
replicated log, and the presenter remembers each occurrence (`AbilityCueOccurrence`: activation, op, tick, the target's
name and ordinal, and not where it is or which way it falls) so the authority's entry for it is not presented again, and
an entry the guess did not make, such as a target only the authority struck, still is. It remembers 64
(`kAbilityGuessedCueMemory`), eight full lists of targets: of more guesses than that before the authority's word for the
first arrives, the oldest are shown twice. A full list on every tick fills it in eight ticks, so it is outrun at a round
trip over about 130 ms; such an ability is better given a slower `every` of its phase's pulse. Records are followed by
identity, not slot, and one that went away and comes back on the wire is not presented again. A guess's pulses fall by
the owner's own frame, as the guess is what is presented while it stands.

## Authoring

Abilities, effects and cue presentations are authored in Kyusu's Abilities
workspace (`docs/editor/ability-workbench.md`): the phase strip, the operations
palette built from the declared catalogs, checks that open the field at fault,
recipes (Blank, Instant, Held / Periodic, Charge / Release, Timed Movement,
Sustained Toggle), and a preview that runs the working data on a fixture character
with the production schedule.

## Worked example: Loss Function

Loss Function (`../loss-function-sencha-abilitykit`, built from the arena template)
authors its six abilities as content alone; its module names none of them.

| Ability | Shape | Mechanisms |
|---|---|---|
| CTX Primary | press: commit, trace, guarded damage, shot and impact cues, recover | costs, `physics.trace`, recipient guard, discrete cues |
| CTX Automatic | press-release: a pulse every six ticks paying a round per pulse | `while` pulses, `per_pulse` costs, pulse cues |
| CTX Charge | the normative charge: actor-time charge, release fires scaled damage | phase progress into a local, guarded transition, cooldown on commit |
| Vector Lunge | a timed `movement.burst` along the aim, completing into the end | `on: complete`, cooldown on start, `simulation` prediction |
| Vector Tether | trace, then a `movement.tether` to the struck point while held | hit guards, `point` anchor, presented beam |
| Overclock | a toggle holding `time.scale` and an `effect.hold` drain while Energy lasts | actor time, continuation on an attribute, cooldown on end |

The CTX modes are three more grants: keys 2 and 3 toggle abilities owning
`Weapon.CTX.Mode.Automatic` or `...Charge` and cancelling each other through
`cancel_tags`, key 1 cancels both; the fire abilities pick by binding `context`.
`Weapon.Firing`, the mode tags and `State.Overclocked` are declared
`replicate_to_all` so other players see them.

## Costs

Measured by `scripts/bench_abilities.sh` (profile preset, performance cores):

Per actor with grants, 2,164 bytes on its row: `AbilityCueLog` 1,544,
`AbilityPresentationState` 488, `ActiveAbilities` 96 (a handle per slot),
`AbilityGrants` 20 (a handle, counts of all, effect-held and transient grants,
and the next id) and `ActorTime` 16. Each
grant adds 48 in `AbilityGrantLists`, and each running or lingering activation 1,008
in `AbilityActivations`. The 2,064 bytes of `AbilityPredictedCues` are only on the
actor a client predicts.

| Actors | Pass, idle | Pass, every actor firing an automatic | Presenting them |
|---|---|---|---|
| 16 | 0.005 ms | 0.009 ms | 0.001 ms |
| 64 | 0.019 ms | 0.032 ms | 0.005 ms |
| 256 | 0.073 ms | 0.126 ms | 0.018 ms |

Grants are stored by how many an actor holds. Against the sixteen-entry row they
replaced, 1,000 actors with four grants each cost the idle pass 2.4% more and the
firing pass the same, and an actor with 64 grants costs what one with sixteen
does (0.081 ms idle for 256 such actors). Effect-held grants cost 4–11% more to
keep in step, and 256 actors each holding 63 of them cost 0.73 ms a tick, a cost
`docs/deferred.md` records with its trigger. Method and tables:
`docs/plans/evidence/actor-caps/results.md`.

Medians per tick over 240 ticks after 60 of warm-up; "firing" is a pulse with a cue
every second tick on every actor. The pass is linear in actors, well under the 1 ms
mark at which a query is worth parallelising, so it stays serial. A firing actor
costs a peer 1,570 B/s, 490 more than a moving one ("Replication").

The bench's `sweeping` rows have every actor give a cue at each of eight targets in every tick. They have not been run on the
profile preset yet. What such a cue is numbered by is found by its hash (`AbilityCueCounts`), so its cost does not grow with
the cues of the tick: timed by itself at -O2 it is about 30 ns a cue, 0.07 ms for the 2,048 cues of 256 actors.

Under many lasting effects, each folding one modifier and some granting abilities
(the shape equipment gives content), measured before the composition work was
ported onto pooled activations, so rerun `scripts/bench_abilities.sh` for current
figures:

| Actors | Infinite effects | Pass, none granting | Pass, granting | Resolve | `RemoveEffectsOwnedBy` |
|---|---|---|---|---|---|
| 100 | 600 | 0.032 ms | 0.047–0.063 ms | 0.019 ms | 0.0003 ms |
| 256 | 1,536 | 0.081 ms | 0.121–0.164 ms | 0.048 ms | 0.0007 ms |
| 256 | 5,120 | 0.083 ms | 0.173–0.191 ms | 0.168 ms | 0.0021 ms |

Granting effects add up to about 0.11 ms of grant synchronisation to the pass;
resolve is about 0.03 µs per effect. Method and the full table:
`docs/plans/evidence/entry-entities/results.md`.

## Architectural smells

Be suspicious when new code:

- adds a per-entity ability object or a state machine class for an ability
- puts an ability, weapon or genre name in engine code (Overclock is content)
- calls physics, animation, audio or a game system from the kit instead of an op
  through the authored API
- registers an attribute-changed callback, or adds and removes a transient flag
  component every tick
- stores a `std::vector` inside a kit component instead of a fixed record
- serializes or sends raw tag, attribute or ability ids instead of names or wire keys
- presents from simulation code, or runs a gameplay operation from a presentation
- writes a client's guess over the authority's record instead of beside it
