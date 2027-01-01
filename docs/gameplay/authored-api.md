# Exposing gameplay to authored content

A game exposes three kinds of contract to authored content — level logic, UI
bindings, and the logic graphs that come next (`docs/plans/kairo.md`):

- a **verb** is an operation content may request: `door.open`;
- a **query** is a question content may ask about the simulation now:
  `inventory.count`, `game.torch.lit`;
- an **event** is an announcement gameplay code makes when something happened:
  `torch.lit`.

Each is ordinary C++ with annotations. `sencha-component-codegen` reads the
annotations and writes the header's companion: the contract each declaration
states and the adapter that turns authored values into a C++ call. Declaring
the vocabulary, binding the implementation and announcing an event stay
explicit calls in the game's own code.

## Declaring

```cpp
#include <authored/AuthoredAnnotations.h>

struct SENCHA_COMPONENT("game.torch") SENCHA_SCHEMA("Torch") Torch
{
    SENCHA_FIELD("lit")
    SENCHA_QUERY("lit")
    SENCHA_LABEL("Lit")
    bool Lit = false;

    SENCHA_QUERY("hot")          // readable, never serialized
    bool Hot = false;

    float InternalTimer = 0.0f;  // neither
};

struct SENCHA_EVENT("torch.lit") SENCHA_EVENT_SOURCE(Torch) TorchLitEvent
{
    SENCHA_FIELD("instigator")
    EntityId Instigator{};
};

class TorchSystem
{
public:
    SENCHA_VERB("torch.ignite") SENCHA_LABEL("Ignite")
    VerbAdmission Ignite(const VerbInvocation& invocation,
                         SENCHA_TARGET("torch", Torch) EntityId torch,
                         SENCHA_ARG("brightness") SENCHA_RANGE(0, 10) std::int32_t brightness = 5,
                         SENCHA_ARG("instigator") std::optional<EntityId> instigator = std::nullopt);

    SENCHA_QUERY("torch.can_ignite")
    bool CanIgnite(SENCHA_TARGET("torch", Torch) EntityId torch) const;
};

#if !defined(SENCHA_CODEGEN)
#  include <src/TorchSystem.sencha.h>
#endif
```

A header of components goes in the game's `COMPONENT_HEADERS`. A header that
declares behaviour — a system's verbs, an event — goes in `API_HEADERS`, which
is generated the same way but is not held to the components-are-data check. The
engine passes its own provider headers the same way
(`SENCHA_ENGINE_API_HEADERS` in `engine/CMakeLists.txt`).

A companion is regenerated when its header changes, or any header the parse of
it read: the generator writes a dependency file beside the companion
(`<Header>.sencha.d`) and the build reads it, so a default that names a constant
or an enumerator from another header follows that header. Under a generator
without dependency files (Visual Studio) only the header itself is tracked.

### Annotation reference

| Annotation | On | Meaning |
|---|---|---|
| `SENCHA_VERB(id)` | method | An operation content may request. Returns `VerbAdmission`, `VerbAnswer`, `VerbRefusal<E>` or `VerbResult<T, E>` (see "What a verb answers"). |
| `SENCHA_LEASE(id)` | method | The acquire half of a lease: its arguments and its contract. Returns as a verb does, but never a `VerbResult`. |
| `SENCHA_LEASE_RELEASE(id)` | method | The release half: takes only `const VerbInvocation&` and returns `VerbAdmission` or `VerbAnswer`. Every lease has one. |
| `SENCHA_LEASE_STANDING(id)` | const method | How an owner's hold stands: takes `const LeaseOwner&`, returns `LeaseStanding`. A `SENCHA_COMPLETES` lease has one and no other lease may. |
| `SENCHA_COSMETIC` | verb, lease | `Scope = Cosmetic`, `Prediction = Presentation`. |
| `SENCHA_PREDICTION(p)` | verb, lease | `AuthorityOnly` (the default) or `Simulation`. A cosmetic verb names none. |
| `SENCHA_COMPLETES` | lease | `Completes = true`: the hold can finish while held. |
| `SENCHA_UPDATES` | lease taking `const VerbInvocation&` | `Updates = true`: new arguments reach a hold as `LeaseStep::Update` rather than a release and an acquire. The method tells the two apart by `invocation.Step`. |
| `SENCHA_REFUSES("a,b")` | verb | Of the reasons its return type's enum names, only these: `Refusals` lists them and no others. |
| `SENCHA_RESULT(key[, C])` | verb | The result a `VerbResult<T, E>` answers, by its key; `C` is the component an entity result is expected to carry. |
| `SENCHA_QUERY(id)` | const method | A question content may ask. |
| `SENCHA_QUERY(name)` | component member | Readable as `<component identity>.<name>`. |
| `SENCHA_EVENT(id)` | struct | A typed announcement; its `SENCHA_FIELD` members are the payload, each with an optional `SENCHA_LABEL` and `SENCHA_TOOLTIP`. |
| `SENCHA_EVENT_SOURCE(C)` | event | The component a source entity is expected to carry. |
| `SENCHA_EVENT_INSTIGATOR(key)` | event | The key of the `EntityId` field that is who is responsible. Commands answering the event carry it as their instigator, and an instigator's cooldown is kept by it. |
| `SENCHA_EVENT_ANSWERED_BY(query)` | event | The query that still answers for it once it is past, as `sensor.occupants` does for `sensor.enter`. The Kairo workspace offers it to a flow that could have missed the event (`docs/editor/kairo-workspace.md`). |
| `SENCHA_RECORD` | struct | A result answered whole, or a record inside a data type: its `SENCHA_FIELD` members are the record's. |
| `SENCHA_DATA_TYPE(name, version)` | struct | A structured-data asset type (see "Data types"). |
| `SENCHA_OPTIONAL` | data member | May be left out of the file; it then keeps its initialiser. |
| `SENCHA_INLINE` | data member | Instead of `SENCHA_FIELD`: a record whose fields sit at this level. |
| `SENCHA_GAMEPLAY_TAG` | data member | A `std::string` naming a gameplay tag. |
| `SENCHA_STABLE_KEY` | data member | A `std::string` that tells a list's elements apart; no two may share one. |
| `SENCHA_DECLARED_KEY` | data member | The same, for a key declared elsewhere that this record names: a copy of the record keeps it. |
| `SENCHA_PARAMETERS_OF(key)` | `std::vector<AuthoredParameterValue>` data member | What it gives is declared by the asset the `SENCHA_DATA_ASSET` member `key` beside it names; Kyusu shows that asset's settings in its place. |
| `SENCHA_TITLED_BY(key)` | `std::vector` of records data member | The member an editor titles each record by (`DataFieldSchema::Editor.TitleKey`); numbered without it. |
| `SENCHA_STEP(x)` | data member | How far one nudge moves a number in an editor. |
| `SENCHA_ARG(key)` | parameter | An argument, by its persisted key. |
| `SENCHA_TARGET(key[, C])` | parameter | An entity argument, optionally expected to carry `C`. On a verb or lease, a target that is not alive is refused before the method runs. A lease is held on its first one: a cosmetic lease with an entity argument must have one. |
| `SENCHA_OMIT_UNREPLICATED` | `std::optional<EntityId>` parameter of a cosmetic verb | See "Left out for other machines". |
| `SENCHA_HELD_POINT` | `Vec3d` parameter, optional or not | See "A place somebody holds". |
| `SENCHA_RANGE(min, max)` | parameter, data member | The numeric range the value accepts, or each component of a vector. |
| `SENCHA_MIN(x)`, `SENCHA_MAX(x)` | parameter, data member | One end of that range, or both; not beside `SENCHA_RANGE`. |
| `SENCHA_UNITS(text)` | parameter, data member, query | `DataFieldSchema::Units`; on a query, of its answer. A decision profile reports a condition too short for its clock by `"s"` (`decision-agent.md`). |
| `SENCHA_WIDGET(name)` | parameter, data member | The editor widget its row uses (`DataFieldSchema::Editor.Widget`), such as `direction`. |
| `SENCHA_ASSET(Kind)` | `AssetRef` parameter, `std::string` data member | The `AssetType` the value names (`Reference.AssetTypeFilter`). |
| `SENCHA_DATA_ASSET(subtype)` | `AuthoredDataRef` parameter, `std::string` data member | A structured-data asset of that subtype, written as the literal or the constant naming it. |
| `SENCHA_PHRASE(text)` | verb, lease, query, event | How it reads with what it is given: see "Phrases". |
| `SENCHA_LABEL`, `SENCHA_DESCRIPTION`, `SENCHA_CATEGORY` | any | Presentation only. On a parameter, the description is its `Summary`. |

A data member is a member of a `SENCHA_RECORD` or `SENCHA_DATA_TYPE` struct.
Every parameter except a leading `const VerbInvocation&` needs `SENCHA_ARG` or
`SENCHA_TARGET`. The annotations expand to nothing outside the generator.

### What the annotations mean

`SENCHA_FIELD` puts a member in the reflected data schema of the record that
contains it. On a component, that schema feeds serialization, the inspector
and replication. On an event, it is the payload. `SENCHA_QUERY` on a component
member is independent of it: the member is readable by authored content as
`<component identity>.<name>` (`game.torch.lit` above), whether or not it is
serialized.

`SENCHA_TARGET("key", Component)` is an entity argument the author is
expected to pick from entities carrying `Component`. `SENCHA_EVENT_SOURCE` says
the same about the entity an event is announced at. Both are **authoring
metadata**: they decide what an editor offers, not what the runtime accepts.
An implementation still checks the entity it was handed, and announcing an
event does not check its source — a development build warns once per event
when a source lacks the declared component, and nothing more. The named type
itself must be a component — declared by `SENCHA_COMPONENT` or
`SENCHA_DECLARE_COMPONENT_TYPE`. A type that exists but is not one fails the
build at the declaration rather than compiling to a constraint that
constrains nothing.

**Left out for other machines.** A cosmetic verb that is relayed may name an entity no other machine is ever told of.
`SENCHA_OMIT_UNREPLICATED` says that what the verb does is still right without that argument, so the rest is sent. Leave
it off where no entity means something else, as "every view" does for a camera effect; the verb is then not sent
([responses.md](responses.md#what-another-machine-can-be-told-of)).

**A place somebody holds.** `SENCHA_HELD_POINT` says that the operation finds by itself which side of a link's opening the
place is on, as anything that ends in `HeldPointFromOwner`, `RayStartFromOwner` or `RaycastFromOwner` does
(`docs/zone/links.md`, "Which side a shot starts on"). It is `DataFieldSchema::HeldPoint` and the reference writes it `held
vector3`. A producer that has already asked must not fill it: an ability's `aim.start` is refused there and the Ability
Workbench does not offer it (`WouldPassOpeningsTwice`).

Identity is always written out. The generator infers only what the compiler
already knows:

- parameter, return and member types;
- whether a query is `const` (it must be);
- C++ default arguments, which become the schema's default and make the argument
  one content may leave out (`Required = false`);
- a leading `const VerbInvocation&` on a verb, which receives the request's
  provenance (`Id`, `Instigator`, `Tick`, `Parent`) and is not an argument;
- `std::optional<T>`, which is the only way to say an argument may be absent,
  and, as a query's return type, the way to answer "does not apply here".

### The value contract

One trait, `AuthoredValueTraits<T>` (`authored/AuthoredValueTraits.h`), decides
what may cross: `bool`, integers, `float` and `double`, `std::string`, enums
with an `EnumSchema`, `EntityId`, `GameplayTagId`, `AssetRef`, floating-point
`Vec<2..4>`, and `std::optional` of any of those. An argument's type is
described and decoded (`IsAuthoredArgumentType`); a result's, a payload
member's or a record member's is described and encoded (`IsAuthoredResultType`).
Some types go one way only:

- **Read in place, for arguments.** `std::string_view` is the argument's own
  text, valid for the call, and `AuthoredDataRef` points at the data asset the
  argument names. A `const T&` parameter is bound to the argument's stored value
  where the trait can lend it (`Borrow`; `AssetRef` can) and decoded into a
  local otherwise (`const std::string&`). A verb that keeps any of them past the
  call copies what it keeps, as it copies anything it queues. With these a
  warmed invocation allocates nothing for a text or an asset argument; a
  `std::string` or a by-value `AssetRef` parameter costs a copy.
- **Read against the World.** A data-definition id with a `NamedIdField`
  (`ItemId`, `AbilityId`, `EquipmentLayoutId`) is written as the definition's
  data asset and decoded by the vocabulary's non-creating `Find` against the
  provider's `AuthoredWorld()`; a definition the World does not declare refuses
  the argument as invalid, and nothing is reserved. A search that should find
  nothing for an undeclared definition takes `AuthoredDataRef` instead
  (`inventory.count`, `.entry`, `.total`).
- **A registered name.** An id whose vocabulary registers names in the World, such as
  `CollisionProfileId`, is written as the name and found the same way (the physics
  queries' `profile`).
- **A tag query.** `GameplayTagQueryNames` is an argument written as a record of
  optional `all`, `any` and `none` lists of tag names, resolved where it runs
  (`effect.remove`'s `kinds`).
- **Answered whole, for results.** `std::vector<T>` answers an array of `T`,
  and a `SENCHA_RECORD` struct a record of its `SENCHA_FIELD` members, in
  declaration order (`equipment.sources` and the physics queries are their
  first consumers). A record's companion specializes `AuthoredValueTraits` for
  it, so it is used where its header's companion is included.

- An authored integer is a signed 64-bit value. Signed types up to 64 bits and
  unsigned types up to 32 are supported; `std::uint64_t` and `std::size_t` are
  not. Decoding into a narrower type refuses a value that does not fit rather
  than wrapping it, and a narrower type declares its own range.
- An authored float is a `double`; decoding into `float` refuses what `float`
  cannot hold.
- An enum crosses as its `EnumSchema` name, never its underlying number.
- A default argument must be a constant a JSON document could spell — a bool,
  number, string or enum. An entity, tag, asset or vector parameter cannot have
  one, and an optional's only default is `std::nullopt`.
- An asset argument is written `{"asset": ...}` (or `{"data": ...}` for a data
  asset) and is a dependency of the asset that writes it: loaded with it, by the
  synchronous and the asynchronous load alike, and held for as long as it is. A
  definition that content declares — an ability, a cue presentation — is held
  while its content is published, so what its operations name is resident before
  any of them runs and is released when the content is. The document cannot know
  the kind the verb takes, so the dependency loads as whatever is at its path;
  the binding then compiles against the mounted assets, which requires the asset
  to be there and of the kind the argument declares
  (`DataReferenceConstraints::AssetTypeFilter`), and compiles the reference to the
  asset as it is now: its id, its current path, and its kind.

A declaration that breaks a rule is refused by the generator or by a
`static_assert` in the companion, naming the header, line, declaration and
parameter.

### Phrases

`SENCHA_PHRASE` says how a verb, lease, query or event reads once it has been
given something, so that a sheet, a map and a log can all say *Hold gate shut*
where the content says `joint.motor_hold`. It is one line over the declaration's
own names:

```cpp
SENCHA_PHRASE("Launch {target} along {direction}[ at {speed}]")
```

- `{name}` is an argument, by its key. On an event it is a field of the payload,
  or `{source}`, the entity it happens at.
- `[ … ]` is said only when every name in it was given. A name that may be left
  out stands only in brackets, and on an event every field of the payload may be.
  One with a default always has something to say, so it may stand outside them.
- A verb or lease is an order ("Launch …"), a query with a yes or no is a
  clause ("{agent}'s order is over"), any other query is what it answers
  ("how {agent}'s order stands"), and an event is a clause ("{source} is
  entered").

A phrase that names what the declaration does not have, or leaves a brace open,
is refused as the declaration is registered (`ValidateAuthoredPhrase`). One that
has none is said by its name. It is presentation and never part of the contract:
changing one breaks no content.

`SayAuthoredPhrase` (`authored/AuthoredPhrase.h`) puts the words in. The editor
finds them, for graphs, responses and abilities alike, in
`editor/common/src/vocabulary/AuthoredWords.h`, and each kind of step has a phrase
of its own over its members (`logic-graphs.md`, "Adding a kind of step").

## Registering and binding

```cpp
void TorchGame::OnRegisterVocabulary(World& world)
{
    (void)DeclareGeneratedVocabulary(world, "torch");
}
```

The build writes `DeclareGeneratedVocabulary` (`app/GeneratedRegistration.h`)
from the headers given to `sencha_game_module`: every component with queryable
members, every event, and every type with verbs or queries. Under it is one
`AuthoredVocabularyScope`, which a test or a tool can use directly.

The scope commits to the verb, query and event catalogs as one transaction:
every batch is validated against its catalog before any catalog changes, so a
provider whose query conflicts with another provider's publishes no verbs and
no events either. The engine reads the installation errors after the hook and
refuses to start on any; an editor reports them. Apart from the engine's own
vocabulary, which `InstallEngineVocabulary` declares into every runtime and
editor World (its verbs, and the `perception.*` queries in
`docs/plans/perception.md`), nothing is registered unless a hook declares it.

```cpp
void TorchGame::OnStart(GameStartupContext&)
{
    Engine& engine = GetEngine();
    engine.Services().Add<TorchSystem>(engine.World().Entities(), *engine.TryAuthoredEvents());
    engine.Services().AddQueriesOf<Torch>();
}
```

`Add` binds the object's verbs and queries with `BindAuthoredApi`, logs any that
did not bind, and unbinds them when the engine closes the services after
`OnShutdown` (`docs/gameplay/game-module.md`, "What a game keeps for a run").

A provider whose vocabulary already holds registration scopes declares a
generated type into them with `DeclareAuthoredApi<T>(verbs, queries)`, which is
what `Declare<T>()` does for verbs and queries. The engine's own vocabulary
declares this way: `InstallEngineVocabulary` holds one scope per catalog and
declares each engine provider type into them, and `EngineVocabularyBindings`
binds each provider object with `BindAuthoredApi`.

`BindAuthoredApi` puts one live object behind every verb and query its type
declares, looking each name up once, and returns the tokens. Resetting them
takes the object away. `Unbound()` lists anything declared that could not be
bound. A component's member queries are bound against a World; their readers
use the World's const access and answer `Unavailable` when the entity has no
such component.

## Data types

A structured-data asset type (`.sdata`) is a struct marked `SENCHA_DATA_TYPE`.
The generator gives it the schema the data editor shows, a compile step that
checks a document against that schema and reads it into the struct, and a line
in the generated registration. There is no hand-written reader.

```cpp
#include <authored/AuthoredAnnotations.h>

struct SENCHA_RECORD WaveGroup
{
    SENCHA_FIELD("enemy") SENCHA_LABEL("Enemy") SENCHA_DATA_ASSET("prefab.spawn")
    std::string Enemy;
    SENCHA_FIELD("count") SENCHA_LABEL("Count") SENCHA_RANGE(1, 64)
    std::uint32_t Count = 1;
};

struct SENCHA_DATA_TYPE("game.wave", 1) SENCHA_LABEL("Wave") Wave
{
    SENCHA_FIELD("music") SENCHA_LABEL("Music") SENCHA_ASSET(Audio) SENCHA_OPTIONAL
    std::string Music;
    SENCHA_FIELD("delay") SENCHA_LABEL("Delay") SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float DelaySeconds = 2.0f;
    SENCHA_FIELD("ends_on") SENCHA_LABEL("Ends on") SENCHA_GAMEPLAY_TAG SENCHA_OPTIONAL
    std::string EndsOn;
    SENCHA_FIELD("groups") SENCHA_LABEL("Groups")
    std::vector<WaveGroup> Groups;

    // Optional: what the schema cannot say. A non-empty answer fails the asset.
    static std::string Finish(Wave& wave);
};

#if !defined(SENCHA_CODEGEN)
#  include <src/Wave.sencha.h>
#endif
```

```json
{ "type": "game.wave", "version": 1,
  "data": { "groups": [ { "enemy": "asset://data/crawler.sdata", "count": 6 } ] } }
```

The header goes in `API_HEADERS`, and the game registers its types from
`OnRegisterDataAssetTypes` with `RegisterGeneratedDataTypes(types, schemas)`
(`app/GeneratedRegistration.h`). The host takes back out whatever that hook
added, so there is no unregister hook. The engine registers its own types the
same way, by hand, in `RuntimeAssets` (`RegisterDataType<T>`,
`assets/data/DataType.h`).

What the struct says:

- **Keys** are what `SENCHA_FIELD` names; they are the stored format, so they
  do not follow a rename of the member.
- **Defaults** are the member initialisers. A member is required unless it is
  `SENCHA_OPTIONAL` or a `std::optional`; an absent optional member keeps its
  initialiser.
- **Member types:** `bool`, integers up to 32 bits, `float`, `double`,
  `std::string`, enums, `Vec<N>`, `SENCHA_RECORD` structs, and `std::vector` or
  `std::optional` of any of them.
- **References** are `std::string` members (or lists or optionals of them):
  `SENCHA_ASSET(Kind)` names an asset of that kind, `SENCHA_DATA_ASSET(subtype)` a
  data asset of that subtype, and both become dependencies of the asset, loaded
  with it. `SENCHA_GAMEPLAY_TAG` names a tag.
- **`SENCHA_STABLE_KEY`** marks the member a list of the record is keyed by. A key
  used twice is refused with both places named.
- **Numbers** take `SENCHA_MIN`, `SENCHA_MAX` or `SENCHA_RANGE`, checked when the
  asset compiles, and `SENCHA_STEP` and `SENCHA_UNITS` for the editor. These
  describe stored data only; on a component field they are refused, because a
  component's values are checked by the system that owns it.
- **`SENCHA_INLINE`**, in place of `SENCHA_FIELD`, puts a record member's fields
  at this level: a struct can share a record without the file gaining a level.
  If two keys meet at one level that way, the schema is refused, and the type
  with it.
- **`AuthoredQuestion`** (`authored/AuthoredQuestion.h`), inline, is a `query` and its `arguments`: a number the asset has
  the game answer. `CompileAskedQueryCall` compiles it and `AskFor` asks it for one entity. Kyusu offers the queries that
  answer a number, and lays out the arguments of the one chosen.
- **`Finish`** runs after the read, on a record or the type itself, for the rules
  that span fields.

The version is the stored format's: raise it, with a migration, only when a file
written at the old one would read differently. `ReadDataType<T>` and
`DataTypeSchema<T>()` read and describe the same type outside the asset
pipeline, for a document embedded in another format. `CheckAndReadAuthoredData`
(`authored/AuthoredDataRead.h`) does the same for a `SENCHA_RECORD`, or a list of
them, inside a document the caller reads.

### Parameters

A definition can leave values to whoever uses it. Abilities, candidate
evaluations and tactics do, through `authored/AuthoredParameters.h`:

- The definition **declares** them: `[ { "key", "type", "default" } ]`, where `type`
  is `number` (when left out), `string` or `tag`, and a string or tag has
  `default_text` in place of `default` (`AuthoredParameter`). `label` and `summary` say
  what an editor calls it and what it does; a number may have `units`, and `min` and `max`,
  which hold for its default and for every value given; one that counts something is `whole`.
- It **uses** one by writing `{ "param": key }` where the value goes.
- A user **gives** values: `[ { "key", "value" } ]`, or `"text"` for a string or tag
  (`AuthoredParameterValue`). What it does not give keeps its default.

A key nobody declared and a value of the wrong kind are reported. An ability
reads its parameters as it runs, since each grant has its own. A definition that
compiles to constants calls `CheckAndFillAuthoredParameters` first. It checks the
document as authored, fills it in and checks it again, and answers where each value
went, so an error can name the parameter an author would change. A schema with
`NumbersNameParameters` accepts a reference wherever a number goes; Kyusu shows it by
name.

A record whose members someone else names, such as a rule's `arguments`, which are its
query's, sets `DataFieldSchema::OpenMembers`: it takes any member, and whoever reads it
checks them. Around it an unknown key is still an error.

## Catalogs

Each World holds three catalogs — `VerbRegistry`, `AuthoredQueryRegistry`,
`AuthoredEventRegistry` — all instances of `AuthoredCatalog`. They hold
metadata only; an editor installs them to offer and validate names without
being able to run anything.

- **Slots.** A name keeps its slot for the catalog's lifetime. A provider that
  stops declaring a name retires its slot rather than freeing it, and a name
  that comes back revives the same slot. A cached id therefore resolves to
  nothing rather than to whatever was declared next.
- **Revisions.** A slot's contract revision moves when its contract changes —
  arguments, result or payload, not presentation — and when a retired name is
  revived.
- **Generation.** Moves on every publish and retirement, so a compiled set can
  tell whether a name that failed to resolve might resolve now.
- **Registration.** A provider declares into a registration scope and commits.
  `CommitTogether` validates every scope's batch against its catalog before
  any catalog changes, so a conflict in one publishes nothing in any.
  `AuthoredVocabularyScope` does this across all three. Refused batches land in
  each catalog's `InstallationErrors`, which the host reads after the vocabulary
  hook; the runtime refuses to start on any, and editors report them.

The same template, outside the World, holds a host's candidate-evaluation
operations (`docs/spatial/candidates.md`); those catalogs are not part of the
authored vocabulary. A literal written in authored data compiles against its
field through `CompileAuthoredLiteral` (`authored/AuthoredLiteral.h`), shared by
verb bindings and the candidate `authored_query` measure. A response's sequence
(`docs/gameplay/responses.md`) compiles each command into an ordinary verb
binding whose inputs are its producer's ports. Consumers that rebuild
when a catalog, the tag vocabulary or an asset moves compare
`BindingDependencyStamp` values.

Bindings and subscriptions are owned by tokens. A token outliving its
dispatcher is inert, and a token cannot remove a replacement bound after it.
Binding or unbinding while a query is being answered, or a verb dispatched, is
refused.

## Verb kinds and classification

A verb definition carries three contract fields beside its arguments, and a
change to any of them moves its revision.

- **Kind.** An `Instant` verb runs once per request through `Invoke`. A
  `Lease` is held: `AcquireLease(binding, inputs, owner)` runs the same checks
  as `Invoke` and hands the implementation `Step = Acquire` with the holder's
  `LeaseOwner` (an entity and an opaque key); `ReleaseLease(verb, owner)` hands
  it `Step = Release` with the owner and no arguments, and the implementation
  ends whatever that owner holds through it. Each refuses the other kind
  (`KindMismatch`), an acquire with no owner is `InvalidArguments`, and a
  release from inside a dispatch is `Reentrant`.
- **When a holder ends.** The dispatcher remembers every hold it accepted
  (`HeldLeases`). At the start of each fixed tick `ReleaseAbandoned` releases,
  as of the tick before, those whose owner's entity has ended. A provider only
  answers `Step = Release` and never looks for dead holders. Code that holds
  something without a verb has nobody to do this for it and lets go itself, from
  the `OnRemove` of the component that holds. An effect is the exception: equipment
  and others apply them with an owner and no verb, so `TickEffects` also ends one
  whose owner is gone, on its next pass.
- **What one holder holds.** An entity can hold for several things at once: two
  abilities, what presents them, a graph. Each numbers its leases with
  `LeaseKeys`, a range no other holder of that entity uses, made from what kind
  of holder it is and its identity. The dispatcher's list is then the only one:
  `LeasesUnder(keys)` is what the holder has, and `ReleaseLeases(keys)` lets go
  of it all, or of what a predicate picks, newest first.
- **How a hold stands.** A lease whose definition `Completes` can be over while
  still held. `StandingOf(world, verb, owner)` answers `Held`, `Completed` (a timed
  burst ran out, a reel arrived) or `Failed` (a tether's anchor is gone), and
  whoever holds it still lets go. It asks the provider with `Step = Probe`, except
  that a hold on an entity that has ended, by the lease's first `SENCHA_TARGET`,
  has failed whatever its provider would say. A lease that does not complete is
  always `Held` and is never probed; `Completes` is part of the contract.
- **Taken again.** An owner that acquires a lease it already holds has the new one in
  place of the old, never both. Refused, a provider may keep the old one or drop it.
- **Scope.** `Gameplay` or `Cosmetic`. A producer states its own scope in
  `VerbInvocationSource::Scope`, and a cosmetic producer that names a gameplay
  verb is refused (`ScopeMismatch`): presentation can never change simulation.
  A gameplay producer may ask for cosmetic operations.
  One that only the authority runs sets `RelayToPeers`: every other machine then
  runs the verb too, or holds the same lease for as long
  (`docs/gameplay/responses.md`, "Authority and the network").
- **Prediction.** `AuthorityOnly`, `Presentation` or `Simulation`: whether a
  predicting client may run the operation for its own pawn, never, wherever
  presentation runs, or as a journaled state change that replay repeats. A
  cosmetic verb cannot be `Simulation` and a gameplay verb cannot be
  `Presentation`; the catalog refuses either.

Animation events are producers with a scope: a cosmetic event bound to a
gameplay verb, or to a lease, is reported when the rig binds
(`anim.event.scope_mismatch`) and refused if it fires anyway.

The generated API declares all three. A lease is three methods on one
identity, because a release carries no arguments and a probe carries only the
owner:

```cpp
SENCHA_LEASE("movement.burst") SENCHA_PREDICTION(Simulation) SENCHA_COMPLETES
VerbAnswer Burst(const VerbInvocation& invocation, SENCHA_TARGET("target", CharacterMovement) EntityId target,
                 SENCHA_ARG("speed") SENCHA_MIN(0) float speed = 10.0f);
SENCHA_LEASE_RELEASE("movement.burst") VerbAnswer EndBurst(const VerbInvocation& invocation);
SENCHA_LEASE_STANDING("movement.burst") LeaseStanding BurstStanding(const LeaseOwner& owner) const;
```

The generated adapter switches on `invocation.Step`: `Release` calls the release
method, `Probe` the standing method (a lease that does not complete is never
probed, and its adapter answers `Refused` to one), and `Acquire` decodes the
arguments and calls the annotated method. The generator refuses a lease without
a release, a completing lease without a standing method, a standing method on a lease
that does not complete, a release that takes arguments, and a result on a lease.

## What a verb answers

An implementation answers a `VerbAnswer`: a `VerbAdmission` and a 16-bit
`Detail`. An implementation that returns a plain `VerbAdmission` answers it with
no detail, and `Bind` takes either.

- **Refused with a reason.** A verb declares the reasons it may refuse with in
  `VerbDefinition::Refusals`, each a code and a name; `VerbRefusalsOf<E>()` lists
  every non-zero value of an enum with an `EnumSchema`, and `VerbAnswerOf(reason)`
  answers `Accepted` for its zero value and `Refused` with the code otherwise.
  A verb whose method returns a reason enum it shares with others declares the
  reasons it actually answers with `SENCHA_REFUSES("busy,in_session")`
  (`VerbRefusalsNamed`), so the catalog and the generated reference list only
  those; a name its enum does not have is asserted. The codes and names are
  part of the contract. The detail is only a number: a
  trace record outlives the module that declared the verb, so a reader resolves
  the name against the verb's catalog entry when it reads, and prints the number
  once that entry is retired.
- **An argument at fault.** `InvalidArguments` and `UnresolvedReference` carry
  one past the argument's slot (`VerbArgumentAnswer`), or 0 when no one argument
  is at fault. The dispatcher's own checks name the slot they reject.
- **Reading it.** `DescribeVerbAnswer(verbs, verb, answer)` reads `refused:
  container_full`, `invalid argument 'count'`, `unresolved reference 'target'`,
  or the admission's name. `VerbInvocationResult::Detail` and
  `VerbTraceRecord::Detail` carry it; a game's C++ compares the detail with its
  own enum. A response that runs a failed command logs it
  (`docs/gameplay/responses.md`, "Diagnostics"), and the Ability Workbench's
  lanes and the animation editor's admissions describe each op's answer.

**A result.** A verb that makes something can say what: `VerbDefinition::Result`
declares the field it answers with, and is part of the contract. A producer that
wants it passes `Invoke(binding, inputs, source, &result)`. The implementation
writes `*invocation.Result` when the pointer is not null and skips encoding when
it is; the dispatcher hands a verb that declares no result a null pointer
whatever the producer asked. The result is checked against the declaration
before it is handed on: a refusal hands on nothing, and a verb that accepts
without writing its result, or writes one of the wrong kind, is a provider
defect — the producer receives no value and the dispatcher logs it once per
verb. A verb that declares a result acts before it returns: one that queues its
work has nothing to answer yet, and cannot declare one. Nothing checks that
rule mechanically. A response's sequence names a command's result and reads it
in a later command (`docs/gameplay/responses.md`, "Results");
`inventory.give` and `inventory.take` answer the entry the units went into.

**From a generated method.** The return type says what the verb declares:

```cpp
VerbAdmission                      // no reasons, no result
VerbAnswer                         // a status and a detail the method sets itself
VerbRefusal<E>                     // E's reasons, from its EnumSchema; E's zero value refuses nothing
VerbResult<T, E = VerbNoReason>    // a value, or E's reason, or a status; needs SENCHA_RESULT
```

`VerbRefusal` and `VerbResult` (`authored/VerbResult.h`) fill `Refusals` from
`EnumSchema<E>`, and `VerbResult` fills `Result` from `T` under the key
`SENCHA_RESULT` names. The adapter encodes the value only when the call was
accepted and a producer asked for it. The adapter also answers the common cases
before the method runs: an argument that does not decode is `InvalidArguments`
naming its slot, and a `SENCHA_TARGET` entity that is not alive is
`UnresolvedReference` naming it. An optional target is checked when it names an
entity. One that names none, as a cue's `target` does when nothing was hit, reaches
the method, which refuses it or shows it on no entity: a sound at its point, a
camera effect in every view. For that check a provider whose verbs take a target answers
`const World& AuthoredWorld() const`; the companion refuses to compile one that
does not. Queries keep answering `Unavailable` for a target that does not apply.

The answer for the same situation is the same whichever verb gives it:

| Situation | Answer |
|---|---|
| A value of the wrong kind, out of range, an unknown enum choice or definition | `InvalidArguments`, naming the argument |
| An entity the request names is not in this World | `UnresolvedReference`, naming the argument |
| An `AuthorityOnly` verb asked where this World is not the authority | `NotAuthority`: the dispatcher answers |
| The feature is not installed in this World | `Unavailable`: nothing is bound, so the dispatcher answers |
| Anything else | `Refused`, with the verb's reason |
| A query whose arguments are well formed but do not apply | `Unavailable` |

The dispatcher checks kind, range and choice from the schema and resolves
entities named by persistent identity; everything else is the verb's.

The dispatcher also checks authority once, for every verb: a host tells it which
World it answers for (`VerbDispatcher::SetWorld`, which the engine sets to
its runtime World), and an `AuthorityOnly` verb invoked where that World's
`SimulationAuthority` says it is not the authority answers `NotAuthority` before
any provider runs, a lease's acquire included. Both producers already withhold
such verbs on a client (a predicting ability pass skips them, responses run only
on the authority), so this guards a direct call: a console line or game C++. A
verb body does not check authority again; a domain function that other code
calls keeps its own check (`Inventory`, `SavedGames`, `LevelChange`,
`WriteCounter`). A dispatcher given no World admits every verb, as
an editor preview's does. The same World is where the dispatcher reads which way
a cosmetic verb's producer falls (`docs/particles/runtime.md`, "Which way they
fall").

## The engine's vocabulary

`InstallEngineVocabulary` (`app/EngineVocabulary.h`) declares, as provider
`engine`, into every runtime and editor World the verbs, leases, queries and
events listed in [the vocabulary reference](../reference/vocabulary.md): each
one's kind, scope and prediction, arguments with their defaults and ranges, a
verb's result and the reasons it may refuse with, and description.

The reference is rendered from the catalog by `RenderVocabularyReference`
(`authored/VocabularyReference.h`), one table per catalog in name order, so a
change to any contract shows as a reviewed diff of that one file.
`VocabularyReference.TheEnginesReferenceIsWhatItsCatalogDeclares` fails with the
difference when the file and the catalog disagree; run it with
`SENCHA_WRITE_VOCABULARY_REFERENCE=1` to rewrite the file. An argument reads
`key: type = default [minimum .. maximum] (units)`, and `key?` is one that may be
left out and has no default.

Both effect operations refuse a target without an attribute set, or without an
attribute the effect modifies. The physics queries are answered only in a host
whose game registered physics. `EngineVocabularyBindings` binds every operation
in the reference into a World's dispatchers; the runtime and the Ability Workbench's preview
both bind through it. The movement leases are described in
`docs/gameplay/movement.md`, "Held motion".

## Spawning a scene

Two operations make a scene at an entity, in the zone that entity is in, at its
place and heading and at the scene's own size. What stands at the top of the scene
falls the way that entity does (`GravityFrame`, of the entity's root), from its first
tick. At an entity with no gravity of its own, such as a marker, it falls as the
scene authors it, which is the World's way unless it says another. At an entity held
past an opening, such as a hand put through a doorway, the scene is made past it, in
the zone that is there (`PlaceFromOwnerAt`, `docs/zone/links.md`, "Which side a shot
starts on"). The two differ in who the scene belongs to.

- **`scene.spawn` makes one that stays.** Its zone keeps it as any gained member
  (`docs/gameplay/saves.md`, "What a zone gained"): it is saved, unloads and
  returns with the zone, and nothing removes it but the game. The scene has one
  entity at its top, since that is what a zone keeps. Loading takes time, so the
  operation answers at once and `scene.spawned`, with the entity at the scene's
  top, or `scene.spawn_failed` is announced at the same entity later. A save, an
  unload or a zone that sleeps in between delays that announcement and does not
  lose it, as long as the entity it was asked at has a persistent id.
- **`scene.spawn_hold` makes one that is there while held.** Nothing about it is
  saved: whoever holds it takes the hold again after a load, and the scene is
  made afresh as it was placed. It is held while it loads, complete once
  everything that stood at the top of the scene is gone, and failed if the scene
  cannot be made or a zone unloads with any of it. Something one of them dropped
  or let go of does not count. One that walked into another zone does, and
  outlives the zone it was made in. Letting go removes what is left of the scene,
  or withdraws it if it is still loading.

What comes back after a load is therefore decided by how much one hold covers.
One hold for three guards in one scene brings back all three; one hold each, at
three spawn points, brings back only those not yet beaten, once the logic
that takes the holds remembers which are done.

Both run on the authority. The scene is replicated by its top entity and the
name of the scene, from which every other machine builds the rest. A held scene
with several entities at its top cannot be named that way and is seen only by
the authority (`docs/deferred.md`, "A spawned scene with several entities at its
top"), so in a networked game take one hold for each.

The console's `spawn` and `despawn` place a scene with neither: it is not saved,
not replicated and announced to nobody.

## From the console

Every declared verb and query can be run from the developer console:

```
verb  <name> [key=value ...]     verb inventory.give into=@me definition=items/key.sdata count=2
                                 verb equipment.equip wearer=@me definition=items/key.sdata
query <name> [key=value ...]     query counter.value name=quest.keys
```

`app/VocabularyCommands.h` builds a binding of constants from the line and
compiles it with `CompileVerbBinding` against the live catalog, so the schema
checks every value and fills every default, then invokes it through the
dispatcher with the local participant as instigator and prints the answer
`DescribeVerbAnswer` gives, and the result when the verb declares one. A value
is read as its argument's kind (`authored/AuthoredConstantText.h`): an entity is
`@me` (the entity this machine controls), `index:generation`, or a persistent
id; an asset or data path may leave out `asset://`. A key the verb does not take
is refused with the keys it does. A lease is refused, since a console line has
no owner to hold one. An `AuthorityOnly` verb is refused where this World is not
the authority: a client connected to a server runs it at the server's console.
Both commands are `Developer` commands.

Two read-outs answer what the verb and query commands cannot, because the
answer is a list (`app/ActorReadoutCommands.h`):

```
ability.list   [entity]   every grant -- ability, key, kind, source, parameters -- and what is running
attribute.list [entity]   every attribute, with its base and current value
```

The entity is read as the verb command reads one and is `@me` when left out.
`graph.waiting [entity]` and `graph.history [entity]` say the same of logic graphs
(`docs/gameplay/logic-graphs.md`), and of every graph when no entity is given.
There is no command to grant, revoke or change: `verb ability.grant`, `verb
ability.revoke` and `verb effect.apply` already do that.

`save.write [slot] [arrival]` and `save.restore [slot]` are aliases for `verb
save.write slot=... arrival=...` and `verb save.restore slot=...`. A developer
command that is not a verb or a query, such as `save.describe`, stays its own
command.

## Handles, not slot numbers

A consumer that stores a reference to a query or an event stores a handle,
never a bare id: `Registry().Resolve(name)` returns `{Catalog, Slot, Contract}`.
Slot numbers are dense and local to one catalog — slot 1 in one World is an
unrelated entry in another — so every dispatcher that takes a handle checks
that it was resolved against its own catalog and that the contract has not
moved since. A handle that fails either check is stale and is refused, never
applied to whatever occupies the slot now. Verbs carry the same three facts in
a `CompiledVerbBinding`.

Vocabulary is not assumed to be immutable after startup. A module that is
reloaded can retire and revive names or change a contract, and handles are
what make that safe: anything resolved against the old contract stops
matching instead of reading the new layout as the old one.

## Queries

`AuthoredQueryDispatcher::Evaluate(handle, arguments, result)` is synchronous
and observational. The implementation receives a `const` target.

- **Arguments.** The caller supplies every argument the query declares, in
  order. A declared default is for whatever compiles the call to fill in — the
  graph compiler materializes it once — so evaluating stays a check and a call;
  an omitted argument is `InvalidArguments`. Arguments are checked against the
  declaration before the implementation runs.
- **Result.** The implementation's answer is checked against the declared
  result before it is handed on. `Value` always means a value the declaration
  allows. An answer of the wrong kind, an enumerator the schema does not list,
  or a number that is not finite is `InvalidResult`: a defect in the provider,
  never blamed on the caller, and never passed through.
- **Other outcomes.** `Unavailable` (the question does not apply here),
  `NotYetKnown` (it applies, and what would answer it is not here yet: a
  sensor that has not sampled, an entity still loading),
  `Unbound` (nothing answers, or what does was bound against an older
  contract) and `Stale` (the handle belongs to another catalog or an older
  contract). A condition never has to read `false` as "this entity has no
  torch".

A method says which by its return type. `T` always has an answer. `std::optional<T>`
has one or does not apply. `AuthoredQueryAnswer<T>` (`authored/AuthoredQueryAnswer.h`)
is a value or the status that says why there is none, for a query that can be asked
before anything can answer it.

An implementation that throws propagates the exception to the caller and
leaves the dispatcher usable.

## Values and conditions

Content that reads values, tests conditions and invokes verbs with them compiles
to one form (`authored/AuthoredCondition.h`), and one type answers it:
`AuthoredEvaluator` (`authored/AuthoredEvaluator.h`). Responses and abilities
each keep their own JSON and their own compiler, and share everything after that.

- **Values.** A constant, an input, or a query with arguments that are values
  too. `Member` takes one member of a record, `Frame` turns a vector out of an
  entity's frame, `Scale` multiplies a number or a vector.
- **Inputs.** What a producer alone knows, offered by index through
  `AuthoredInputs`: a response's ports and earlier results; an ability's ports,
  parameters, locals, attributes and trigger. A new producer implements that one
  function and gets every condition.
- **Placed entities.** A constant that names a placed entity is whichever entity
  carries the identity at the moment it is read, and so is an input that names
  one that way (`AuthoredValue::PersistentEntity`), alone or in a list, which
  then holds those that are here. A producer that keeps a value for later reads
  it with `ReadToKeep`, which leaves the identity in it. A verb given one that is
  not here is refused as an `UnresolvedReference`.
- **Conditions.** A comparison of a value with others, an entity by its
  components and tags, whether an entity is gone, a tag by a tag query, and all,
  any and not of those. They
  stand in one table and name each other by index.
- **Comparing.** Numbers compare as doubles, in any of six ways. True or false,
  text, a choice, a tag and an entity are only equal or not. A compiler refuses
  any other pair (`AuthoredComparisonRefusal`).

A condition answers yes, no or not known.

| What is read | The condition | `not` of it |
|---|---|---|
| A value the comparison fits | yes | no |
| Nothing: a query that is `Unavailable`, a local that is unset | no | yes |
| Not known: a query that is `NotYetKnown`, an input its producer cannot tell yet, anything read of or through an entity that is not here | not known | not known |
| A query that could not be asked: arguments it refuses, nobody to answer it, an answer it did not declare | not known | not known |
| A condition its World could not resolve | not known | not known |

Only yes passes. "All" is not known when no part is no and one is not known;
"any", when no part is yes and one is not known. A placed entity that is not
here is known to be none of those that are, so comparing with it is a plain no
for `equals` and yes for `not_equals`.

`{"gone": <entity>}` is the one question an absent entity answers: yes when it
ended or was never given, no when it is here or its zone is only not loaded
(`docs/zone/membership.md`, "Gone or only away").

## Inspector keys

Kyusu lays authored values, conditions and commands out in one place
(`editor/common/src/vocabulary/`), for a response, an ability and a graph alike.
An edit names the row it is made to by a key, which follows the members the JSON
is written with. `<key>` is whatever holds it.

| Key | Is |
|---|---|
| `<key>.source` | where a value comes from: `Constant`, `Entity`, or a kind of thing that can be read there |
| `<key>.value` | the constant, or which of them: a port, a slot, a query, or a member of a record one answers |
| `<key>.frame` | the entity whose frame a vector is turned out of, or `World` |
| `<key>.arguments.<name>.…` | a value a query, a verb, an event or a graph is given; a value again |

A choice offers only what fits the field: its kind, its range and what the thing
it names can be. Choosing another port, query or result keeps the `frame` and
`scale` the value had. A value typed for an argument nothing sets yet sets it as
a constant.

A sequence has two lists, `conditions` and `commands`, whose entries are `c<n>`
and `k<n>`.

| Key | Is |
|---|---|
| `c<n>.entity`, `.has`, `.tags.all`, `.tags.any`, `.tags.none` | an entity by what it has |
| `c<n>.tag` and the same `.tags` | a tag by a tag query |
| `c<n>.gone` | an entity that is gone |
| `c<n>.query`, `.arguments.<name>.…`, and `.expect` or `.require.min` and `.require.max` | a query that answers yes or no, or a number |
| `c<n>.value`, `.is.<comparison>.compare`, `.is.<comparison>.source` and the rest of a value | a value, and each comparison made with it |
| `c<n>.c<m>.…` | a condition within `all`, `any` or `not` |
| `c<n>.unknown` | one that is no condition, shown as it is written |
| `k<n>.<member>.…` | a command: a step, by its members (`logic-graphs.md`, "Inspector keys") |

## Events

```cpp
VerbAdmission TorchSystem::Ignite(const VerbInvocation& invocation, EntityId entity, ...)
{
    Torch* torch = World_.TryGet<Torch>(entity);
    if (torch == nullptr)
        return VerbAdmission::InvalidArguments;
    if (torch->Lit)
        return VerbAdmission::Accepted;  // nothing changed, nothing announced
    torch->Lit = true;
    Events_.Announce(entity, TorchLitEvent{ .Instigator = invocation.Instigator }, { .Cause = invocation.Id });
    return VerbAdmission::Accepted;
}
```

`AuthoredEventDispatcher::Announce` is the one way to say that something
happened, at an entity or, with an invalid one, at none. It does not say who
hears it. Its receipt says whether anyone did:

| Outcome | Means |
|---|---|
| `Unheard` | nobody listens for it here; nothing was encoded or queued |
| `Heard` | someone listens for it here. `Admitted` counts the authored answers that will run, which is none when each is cooling down or had no room |
| `Refused` | the event is not declared, its payload is not what was declared (an unlisted enum choice, a non-finite number; one error per event), the queue is full, or the dispatcher is closing. Nobody heard it, so announcing it again is safe |

One happening with an end at each of several entities, such as crossing a link,
is one `AnnounceAtEach`: each end hears it, and whoever listens anywhere hears
it once.

There are two ways to listen from C++:

- **Subscribe**, to one event, at one entity or at any. A subscriber is told at
  the drain, below. It is found by its event and entity, so a subscriber to
  another entity costs an announcement nothing. It hears what is announced after
  it subscribed.
- **Receive**, for a system that judges each announcement as it is made and
  keeps the ones it will act on (`ResponsesSystem`). `AuthoredAnnouncement::Hold`
  encodes it on the first call and shares that one occurrence with everyone who
  keeps it, until the last lets go. While it is offered something a receiver
  announces nothing and adds or removes no receiver, which a debug build asserts.

The engine drains the subscribers' queue once per fixed tick, right after fixed
logic and before physics:

- occurrences are delivered first in first out, each to its subscribers in the
  order they subscribed, optionally filtered to one source entity. A
  subscription is made with a handle and hears only the contract it resolved:
  if the payload's declaration changes, it stops hearing the event until it
  subscribes again;
- anything announced during the drain joins the tail and is delivered by the
  same drain, until the queue is empty. A chain — rotate A, A rotated, rotate
  B, B rotated, rotate C — completes in one tick, with no call nested inside
  another. No verb dispatch is in progress during a drain, so a subscriber
  invoking a verb is an ordinary request;
- an event announced outside fixed logic, or during physics, is delivered at
  the next tick's drain;
- a chain completes in one tick only when the verbs it invokes act immediately.
  A verb that queues its work, as the arena's score does, applies it at the
  next tick's fixed logic, and its announcement follows then.

Each occurrence carries its cause — the verb request whose operation announced
it, and the occurrence being delivered at the time — and the root of its chain.
A subscriber that invokes a verb passes the cause as the request's parent.

**Change events are announced by the code that made the change, and only when
something changed.** A request to light a lit torch lights nothing and
announces nothing. There is no automatic change detection: a query answers
"what is true now", an event says "this happened", and neither is derived from
the other.

### Runaway chains

A drain has a budget of subscriber calls (`authored.events.drain_budget`, 4096
by default). A drain that spends it stops, keeps the rest queued in order for
the next tick, logs the recent deliveries, and marks the chains still queued as
suspect. A chain still running after `authored.events.quarantine_after`
consecutive exhausted drains (2 by default) is quarantined: its queued
occurrences are discarded, the report — root, tick, discarded count and trace
— is kept on `AuthoredEventDispatcher::LastQuarantine()`, and a debug build
stops there (`authored.events.trap_on_quarantine`). Other chains carry on.

This is a cutoff for sustained work, not cycle detection. A reaction that
announces the event it reacts to is the usual cause, but a finite chain long
enough to outlast the threshold is cut off too; raise the threshold, or the
budget, for content that legitimately does that much in one burst.

`authored.events.queue_capacity` bounds how many occurrences may wait. The
occurrence being delivered does not count against it, so a subscriber can
always queue its reaction while one waiting place is free, even when the queue
was full as the drain began. An announcement a full queue has no room for is
refused, counted and logged, never dropped silently, and refused for everyone:
receivers are not offered it either. That is what makes announcing it again safe,
as an attribute crossing is, since nobody hears it twice. The price is that a
producer that does not try again loses it for its authored answers too, though it
is the subscribers' queue that was full. Only an event with a subscriber can meet
a full queue.

## Reading the generated code

A companion is plain C++ and meant to be read. For each verb it has a
`Describe_<Method>` that builds the `VerbDefinition` the way a person would and
an `Invoke_<Method>` that decodes each argument slot and calls the method; for
each query a `Describe_` and an `Evaluate_`; for each event a `DescribeEvent`
and an `Encode`; for each record an `AuthoredValueTraits` specialization; and a
table listing them. Each verb, lease and query also has
`static constexpr std::string_view Name_<Method>`, so C++ that must name it — a
test, a menu binding — reads the declaration instead of keeping a second
constant. Registries hold only the
definitions; the adapters live behind the dispatchers' tokens, which is why
`Engine::Services()` resets every token it holds once the game has shut down,
before the module unloads.

The test that answers "who does what" is always a search in ordinary C++:

| Question | Where to look |
|---|---|
| What exposes this node? | The `SENCHA_*` annotation. |
| What runs? | The annotated method. |
| Who owns its dependencies? | The provider object's constructor. |
| Who registered it? | The game's `OnRegisterVocabulary`. |
| Who made it live? | The `BindAuthoredApi` call. |
| Who announced this event? | `Announce` with the event type. |
