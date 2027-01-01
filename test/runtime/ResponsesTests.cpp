#include "CapturedLog.h"

#include "GeneratedVerbCall.h"
#include <gtest/gtest.h>

#include "../support/TurnedUps.h"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/JointBreakSystem.h>
#include <assets/data/DataAssetCache.h>
#include <core/assets/AssetStoreTable.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredCondition.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/CosmeticVerbLog.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <app/LinkTraversalSystem.h>
#include <movement/LinkCrossedEvent.h>
#include <zone/ResolvedLinks.h>
#include <logic/AttributeCrossed.h>
#include <logic/Counter.h>
#include <authored/AuthoredApi.h>
#include <logic/CounterVocabulary.h>
#include <logic/EntitySlots.h>
#include <logic/ResponseMemory.h>
#include <logic/ResponseSet.h>
#include <logic/ResponseVerbs.h>
#include <logic/Responses.h>
#include <logic/ResponsesSerializer.h>
#include <logic/ResponsesSystem.h>
#include <logic/SensorEventSystem.h>
#include <logic/SensorEvents.h>
#include <logic/steps/LogicLimits.h>
#include <net/NetCosmeticVerb.h>
#include <physics/JointBinding.h>
#include <physics/JointBrokenEvent.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/PhysicsJoint.h>
#include <physics/components/SensorFilter.h>
#include <spline/Spline.h>
#include <spline/SplineArrivedEvent.h>
#include <spline/SplineFollowSystem.h>
#include <spline/SplineFollowVerbs.h>
#include <spline/SplineStops.h>
#include <world/relocation/Relocation.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/held/Held.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <authored/AuthoredValueTraits.h>
#include <zone/ZoneStateStore.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Entities answering what is announced at them, at an entity they name, or
// anywhere, through their own bindings, at a pass of a later tick. Sensor
// samples are written straight into SensorOverlaps, as the physics step would,
// and native events are announced as a game system would, so each contract is
// seen without a body or a weapon in the way.

namespace
{
// A native occurrence, as a game declares one: something struck the subject.
struct TestStruck
{
    EntityId Instigator;
    GameplayTagId Attack;
    Vec3d Point;
};

// Another: someone used the subject.
struct TestUsed
{
    EntityId User;
};

// Another: the subject was parted from what held it, for one of several reasons.
struct TestParted
{
    std::string Reason;
    double Distance = 0.0;
};

// A payload its declaration refuses: the attack given as an entity.
struct TestMisstruck
{
    EntityId Instigator;
};
} // namespace

template <>
struct AuthoredApiDefinition<TestStruck>
{
    static constexpr std::string_view EventName = "test.struck";
    static void Encode(const TestStruck& event, AuthoredArguments& payload)
    {
        payload.Resize(3);
        payload.Set(0, AuthoredValue::Entity(event.Instigator));
        payload.Set(1, AuthoredValue::Tag(event.Attack));
        payload.Set(2, AuthoredValue::Vector({ { event.Point.X, event.Point.Y, event.Point.Z }, 3 }));
    }
};

template <>
struct AuthoredApiDefinition<TestUsed>
{
    static constexpr std::string_view EventName = "test.used";
    static void Encode(const TestUsed& event, AuthoredArguments& payload)
    {
        payload.Resize(1);
        payload.Set(0, AuthoredValue::Entity(event.User));
    }
};

template <>
struct AuthoredApiDefinition<TestParted>
{
    static constexpr std::string_view EventName = "test.parted";
    static void Encode(const TestParted& event, AuthoredArguments& payload)
    {
        payload.Resize(2);
        payload.Set(0, AuthoredValue::Enum(event.Reason));
        payload.Set(1, AuthoredValue::Float(event.Distance));
    }
};

template <>
struct AuthoredApiDefinition<TestMisstruck>
{
    static constexpr std::string_view EventName = "test.struck";
    static void Encode(const TestMisstruck& event, AuthoredArguments& payload)
    {
        payload.Resize(3);
        payload.Set(0, AuthoredValue::Entity(event.Instigator));
        payload.Set(1, AuthoredValue::Entity(event.Instigator));
        payload.Set(2, AuthoredValue::Vector({ { 0.0, 0.0, 0.0 }, 3 }));
    }
};

namespace
{

struct RecordedCall
{
    std::string Verb;
    EntityId Target;
    double Amount = 0.0;
    AuthoredVectorValue Direction;
    EntityId Producer;
    EntityId Instigator;
    std::uint64_t Tick = 0;
};

class RecordingOperation
{
public:
    RecordingOperation(std::string verb, std::vector<RecordedCall>& calls, VerbAdmission answer)
        : Verb(std::move(verb))
        , Calls(calls)
        , Answer(answer)
    {
    }

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        RecordedCall call;
        call.Verb = Verb;
        call.Producer = invocation.Producer;
        call.Instigator = invocation.Instigator;
        call.Tick = invocation.Tick;
        (void)invocation.Arguments->TryGetEntity(0, call.Target);
        (void)invocation.Arguments->TryGetFloat(1, call.Amount);
        (void)invocation.Arguments->TryGetVector(2, call.Direction);
        Calls.push_back(call);
        return Answer;
    }

private:
    std::string Verb;
    std::vector<RecordedCall>& Calls;
    VerbAdmission Answer;
};

// A verb whose operation strikes its target: a reaction that makes another.
class StrikingOperation
{
public:
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        EntityId target;
        if (Events == nullptr || !invocation.Arguments->TryGetEntity(0, target))
            return VerbAdmission::InvalidArguments;
        (void)Events->Announce(target, TestStruck{ invocation.Producer, Attack, {} });
        return VerbAdmission::Accepted;
    }

    AuthoredEventDispatcher* Events = nullptr;
    GameplayTagId Attack;
};

// Whether the entity carries the tag Test.Red, as a query a condition can ask.
class RedQuery
{
public:
    explicit RedQuery(const World& world, GameplayTagId red)
        : Entities(world)
        , Red(red)
    {
    }

    static AuthoredQueryStatus Evaluate(const RedQuery& self, std::span<const AuthoredValue> arguments,
                                        AuthoredValue& result)
    {
        EntityId target;
        if (arguments.empty() || !arguments[0].TryGetEntity(target) || !self.Entities.IsAlive(target))
            return AuthoredQueryStatus::Unavailable;
        const GameplayTagContainer* tags = self.Entities.TryGet<GameplayTagContainer>(target);
        result = AuthoredValue::Bool(tags != nullptr && tags->HasExact(self.Red));
        return AuthoredQueryStatus::Value;
    }

private:
    const World& Entities;
    GameplayTagId Red;
};

// How many stacks of Test.Red the entity carries: a number a condition bounds.
class StacksQuery
{
public:
    explicit StacksQuery(const World& world, GameplayTagId red)
        : Entities(world)
        , Red(red)
    {
    }

    static AuthoredQueryStatus Evaluate(const StacksQuery& self, std::span<const AuthoredValue> arguments,
                                        AuthoredValue& result)
    {
        EntityId target;
        if (arguments.empty() || !arguments[0].TryGetEntity(target) || !self.Entities.IsAlive(target))
            return AuthoredQueryStatus::Unavailable;
        const GameplayTagContainer* tags = self.Entities.TryGet<GameplayTagContainer>(target);
        result = AuthoredValue::Int(tags != nullptr ? tags->StackCount(self.Red) : 0);
        return AuthoredQueryStatus::Value;
    }

private:
    const World& Entities;
    GameplayTagId Red;
};

// A record answer: how far, and which way. Exercises a value read from a
// query's member.
class ReachQuery
{
public:
    static AuthoredQueryStatus Evaluate(const ReachQuery&, std::span<const AuthoredValue>, AuthoredValue& result)
    {
        result = AuthoredValue::Record({ AuthoredValue::Float(4.5), AuthoredValue::Bool(true) });
        return AuthoredQueryStatus::Value;
    }
};

class OneMoreQuery
{
public:
    static AuthoredQueryStatus Evaluate(const OneMoreQuery&, std::span<const AuthoredValue> arguments,
                                        AuthoredValue& result)
    {
        double number = 0.0;
        if (!arguments[0].TryGetFloat(number))
            return AuthoredQueryStatus::Unavailable;
        result = AuthoredValue::Float(number + 1.0);
        return AuthoredQueryStatus::Value;
    }
};

DataFieldSchema RecordArguments()
{
    DataFieldSchema root = EmptyVerbArguments();
    root.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
    DataFieldSchema amount = MakeDataField(DataFieldKind::Float, "amount", "Amount");
    amount.Required = false;
    amount.Default = 1.0;
    root.Children.push_back(std::move(amount));
    DataFieldSchema vector = MakeDataField(DataFieldKind::Vector, "direction", "Direction");
    vector.VectorLength = 3;
    DataFieldSchema direction = MakeDataField(DataFieldKind::Optional, "direction", "Direction");
    direction.Required = false;
    direction.Children.push_back(std::move(vector));
    root.Children.push_back(std::move(direction));
    return root;
}

AuthoredEventDefinition StruckEvent(bool withDistance = false)
{
    AuthoredEventDefinition struck;
    struck.Name = "test.struck";
    struck.DisplayName = "Struck";
    struck.Payload.Children.push_back(MakeDataField(DataFieldKind::Entity, "instigator", "Instigator"));
    struck.Payload.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "attack", "Attack"));
    DataFieldSchema point = MakeDataField(DataFieldKind::Vector, "point", "Point");
    point.VectorLength = 3;
    struck.Payload.Children.push_back(std::move(point));
    if (withDistance)
        struck.Payload.Children.push_back(MakeDataField(DataFieldKind::Float, "distance", "Distance"));
    struck.Instigator = "instigator";
    return struck;
}

JsonValue Json(std::string_view text)
{
    std::optional<JsonValue> parsed = JsonParse(text);
    EXPECT_TRUE(parsed.has_value()) << text;
    return parsed.value_or(JsonValue());
}

// One binding's text: "key": {"on": ..., "sequence": ..., policy...}.
std::string Binding(std::string_view key, std::string_view on, std::string_view sequence,
                    std::string_view policy = {})
{
    std::string text = "\"" + std::string(key) + "\": {\"on\": \"" + std::string(on) + "\", \"sequence\": "
                     + std::string(sequence);
    if (!policy.empty())
        text += ", " + std::string(policy);
    return text + "}";
}

std::string Bindings(std::initializer_list<std::string> bindings)
{
    std::string text = "{";
    for (const std::string& binding : bindings)
        text += (text.size() > 1 ? ", " : "") + binding;
    return text + "}";
}

constexpr std::string_view kRecordActivator = R"({"commands": [
    {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})";
constexpr std::string_view kRecordSelf = R"({"commands": [
    {"verb": "test.record", "arguments": {"target": {"port": "self"}}}]})";
constexpr std::string_view kSecondSelf = R"({"commands": [
    {"verb": "test.second", "arguments": {"target": {"port": "self"}}}]})";
constexpr std::string_view kRecordInstigator = R"({"commands": [
    {"verb": "test.record", "arguments": {"target": {"port": "instigator"}}}]})";

constexpr std::string_view kEffect = "asset://effects/burst.sdata";

// One loaded asset that the World's components may hold, and the loader's own hold on it.
class LoadedEffect
{
public:
    explicit LoadedEffect(World& world) : Entities(world)
    {
        AssetStoreTable stores;
        stores.Add(AssetType::Data, AssetArity::Single, Cache);
        Entities.SetResource(std::move(stores));
        Loading = AssetLease::Adopt(AssetType::Data, Cache,
                                    Cache.Register(kEffect, "test.effect", std::make_shared<const int>(1)).ToToken());
    }
    ~LoadedEffect() { Entities.SetResource(AssetStoreTable{}); }
    LoadedEffect(const LoadedEffect&) = delete;
    LoadedEffect& operator=(const LoadedEffect&) = delete;

    void FinishLoading() { Loading.Reset(); }
    [[nodiscard]] bool IsLoaded() const { return Cache.IsResident(kEffect); }

private:
    World& Entities;
    DataAssetCache Cache;
    AssetLease Loading;
};

// A command that names the effect, as data or as an asset whose kind the text does not say.
std::string NamesTheEffect(std::string_view reference = "data")
{
    return std::format(R"({{"commands": [{{"verb": "test.record", "arguments": {{
        "target": {{"port": "self"}}, "label": {{"{}": "{}"}}}}}}]}})", reference, kEffect);
}

class ResponsesFixture : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Lines = &Logging.AddSink<CapturedLog>();
        ComponentRegistrar registrar(WorldState);
        registrar.Add<Responses>();
        registrar.Add<EntitySlots>();
        registrar.Add<GameplayTagContainer>();
        registrar.Add<LocalTransform>();
        registrar.Add<WorldTransform>();
        registrar.Add<PersistentIdComponent>();
        registrar.Add<Held>();
        registrar.Add<Counter>();
        registrar.Add<Parent>();
        registrar.Add<GravityFrame>();
        RegisterPhysicsComponents(registrar);
        WorldState.AddResource<PersistentEntityIndex>();
        (void)InstallHeldRecords(WorldState);
        ZoneState = &WorldState.AddResource<ZoneStateStore>();

        Tags = &WorldState.AddResource<GameplayTagRegistry>();
        Red = *Tags->RegisterTag("Test.Red");
        Charge = *Tags->RegisterTag("Test.Attack.Charge");
        Strong = *Tags->RegisterTag("Test.Attack.Charge.Strong");
        Default = *Tags->RegisterTag("Test.Attack.Default");

        InstallAuthoredVocabulary(WorldState);
        Verbs = FindVerbRegistry(WorldState);
        {
            VerbRegistrationScope scope(*Verbs, "test");
            AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(WorldState), "test");
            for (const char* name : { "test.record", "test.second", "test.refuse", "test.strike" })
            {
                VerbDefinition verb;
                verb.Name = name;
                verb.Arguments = RecordArguments();
                (void)scope.Declare(std::move(verb));
            }
            VerbDefinition sound;
            sound.Name = "test.sound";
            sound.Arguments = RecordArguments();
            sound.Scope = AuthoredScope::Cosmetic;
            sound.Prediction = AuthoredPrediction::Presentation;
            (void)scope.Declare(std::move(sound));
            DeclareResponseVocabulary(scope, events);
            DeclareAuthoredEvent<LinkCrossed>(events);
            DeclareAuthoredEvent<JointBroken>(events);
            DeclareAuthoredEvent<AttributeCrossed>(events);
            DeclareAuthoredEvent<CounterChanged>(events);
            (void)events.Declare(StruckEvent());
            AuthoredEventDefinition used;
            used.Name = "test.used";
            used.Payload.Children.push_back(MakeDataField(DataFieldKind::Entity, "user", "User"));
            used.Instigator = "user";
            (void)events.Declare(std::move(used));
            AuthoredEventDefinition parted;
            parted.Name = "test.parted";
            DataFieldSchema reason = MakeDataField(DataFieldKind::Enum, "reason", "Reason");
            reason.EnumChoices = { { "dropped", "Dropped", {} }, { "torn", "Torn away", {} }, { "linked", "Parted by a link", {} } };
            parted.Payload.Children = { std::move(reason), MakeDataField(DataFieldKind::Float, "distance", "Distance") };
            (void)events.Declare(std::move(parted));
            ASSERT_TRUE(CommitTogether(scope, events));
        }
        {
            AuthoredQueryRegistrationScope scope(*FindAuthoredQueryRegistry(WorldState), "test");
            AuthoredQueryDefinition red;
            red.Name = "test.is_red";
            red.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
            red.Result = MakeDataField(DataFieldKind::Bool, "result", "Red");
            (void)scope.Declare(std::move(red));
            AuthoredQueryDefinition stacks;
            stacks.Name = "test.stacks";
            stacks.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
            stacks.Result = MakeDataField(DataFieldKind::Int, "result", "Stacks");
            (void)scope.Declare(std::move(stacks));
            AuthoredQueryDefinition reach;
            reach.Name = "test.reach";
            reach.Result = AuthoredRecordRoot();
            reach.Result.Children.push_back(MakeDataField(DataFieldKind::Float, "distance", "Distance"));
            reach.Result.Children.push_back(MakeDataField(DataFieldKind::Bool, "clear", "Clear"));
            (void)scope.Declare(std::move(reach));
            AuthoredQueryDefinition oneMore;
            oneMore.Name = "test.one_more";
            oneMore.Arguments.Children.push_back(MakeDataField(DataFieldKind::Float, "than", "Than"));
            oneMore.Result = MakeDataField(DataFieldKind::Float, "result", "One more");
            (void)scope.Declare(std::move(oneMore));
            ASSERT_TRUE(scope.Commit());
        }

        Dispatcher = std::make_unique<VerbDispatcher>(*Verbs);
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(WorldState));
        Record = std::make_unique<RecordingOperation>("test.record", Calls, VerbAdmission::Accepted);
        Second = std::make_unique<RecordingOperation>("test.second", Calls, VerbAdmission::Accepted);
        Refuse = std::make_unique<RecordingOperation>("test.refuse", Calls, VerbAdmission::Refused);
        Operations = std::make_unique<ResponseOperations>(WorldState, Loop);
        RedAnswer = std::make_unique<RedQuery>(WorldState, Red);
        StacksAnswer = std::make_unique<StacksQuery>(WorldState, Red);
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.record"), *Record));
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.second"), *Second));
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.refuse"), *Refuse));
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.strike"), Strike));
        ResponseVerbs = BindAuthoredApi(Dispatcher.get(), nullptr, *Operations);
        QueryToken = Queries->Bind<&RedQuery::Evaluate>(FindAuthoredQueryRegistry(WorldState)->Find("test.is_red"),
                                                       *RedAnswer);
        StacksToken = Queries->Bind<&StacksQuery::Evaluate>(
            FindAuthoredQueryRegistry(WorldState)->Find("test.stacks"), *StacksAnswer);
        ReachToken = Queries->Bind<&ReachQuery::Evaluate>(FindAuthoredQueryRegistry(WorldState)->Find("test.reach"),
                                                         Reach);
        OneMoreToken = Queries->Bind<&OneMoreQuery::Evaluate>(
            FindAuthoredQueryRegistry(WorldState)->Find("test.one_more"), OneMore);

        Overlaps = &WorldState.AddResource<SensorOverlaps>();
        Logic.Add(StoragePartitionId::Default());
        Events = std::make_unique<AuthoredEventDispatcher>(*FindAuthoredEventRegistry(WorldState),
                                                           Logging.GetLogger<AuthoredEventDispatcher>());
        System = &RegisterResponsesSystem(
            Schedule, WorldState,
            { .Clock = Loop, .Verbs = *Dispatcher, .Events = *Events, .Queries = Queries.get() }, Console, Logging);
        (void)RegisterSensorEventSystem(Schedule, WorldState, *Events, Logging);
        Strike.Events = Events.get();
        Strike.Attack = Charge;
        Schedule.Init();
    }

    void TearDown() override
    {
        Schedule.Shutdown();
        QueryToken.Reset();
        StacksToken.Reset();
        ReachToken.Reset();
        OneMoreToken.Reset();
        ResponseVerbs.Reset();
        for (VerbBindingToken& token : Tokens)
            token.Reset();
    }

    EntityId Place(const std::string& bindings, StoragePartitionId partition = StoragePartitionId::Default())
    {
        const EntityId entity = WorldState.CreateEntity(partition);
        WorldState.AddComponent<Responses>(entity, Responses{});
        EXPECT_TRUE(SetResponseBindings(WorldState, entity, Json(bindings)));
        return entity;
    }

    // One sensor binding answering `on`, keyed "b".
    EntityId PlaceSensor(std::string_view on, std::string_view sequence, std::string_view policy = {},
                         StoragePartitionId partition = StoragePartitionId::Default())
    {
        return Place(Bindings({ Binding("b", on, sequence, policy) }), partition);
    }

    // How many responses will run for it.
    template <HasAuthoredEvent E>
    std::uint32_t Announce(EntityId at, const E& event)
    {
        return Events->Announce(at, event).Admitted;
    }

    // As a placed entity, which another's binding can name.
    EntityId PlaceNamed(PersistentEntityId identity)
    {
        const EntityId entity = WorldState.CreateEntity();
        WorldState.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ identity });
        return entity;
    }

    const Responses& StateOf(EntityId entity) { return *WorldState.TryGet<Responses>(entity); }

    // The physics step's sample at the current tick: these pairs are occupied.
    void Sample(std::initializer_list<SensorPair> occupied)
    {
        Overlaps->Begin();
        for (const SensorPair& pair : occupied)
            EXPECT_TRUE(Overlaps->Observe(pair, true));
        EXPECT_TRUE(Overlaps->Commit(TickIndex));
    }

    // The clock moves to the next fixed tick; producers that run now run
    // before the response pass does.
    void Advance()
    {
        Loop.EndFixedTick();
        ++TickIndex;
        ASSERT_EQ(Loop.GetTickIndex(), TickIndex);
    }

    void RunPass()
    {
        FixedLogicContext fixed{
            .Config = Config,
            .Runtime = Runtime,
            .Time = FixedSimTime{ .DeltaSeconds = 0.1, .TickIndex = TickIndex },
            .Entities = WorldState,
            .Partitions = Logic,
        };
        Schedule.RunFixedLogic(fixed);
    }

    void Tick()
    {
        Advance();
        RunPass();
    }

    // A sample, then the pass that reads it.
    void Step(std::initializer_list<SensorPair> occupied)
    {
        Sample(occupied);
        Tick();
    }

    JsonValue SavedOf(EntityId entity)
    {
        SceneSerializationContext context(Logging);
        context.Purpose = SceneRecordPurpose::Save;
        JsonWriteArchive archive;
        EXPECT_TRUE(MakeResponsesSerializer()->Save(archive, entity, WorldState, context));
        return archive.TakeValue();
    }

    EntityId LoadedFrom(const JsonValue& saved, StoragePartitionId partition = StoragePartitionId::Default())
    {
        SceneSerializationContext context(Logging);
        const EntityId entity = WorldState.CreateEntity(partition);
        JsonReadArchive archive(saved);
        EXPECT_TRUE(MakeResponsesSerializer()->LoadIntoWorld(archive, entity, WorldState, context));
        return entity;
    }

    void Residency(ZoneResidencyChangeKind kind, StoragePartitionId partition, ZoneId zone = ZoneId{ 1 },
                   ZoneParticipation now = {})
    {
        ZoneResidencyChange change;
        change.Kind = kind;
        change.Zone = zone;
        change.Partition = partition;
        change.Current = now;
        ZoneResidencyContext residency{ .Config = Config, .Entities = WorldState, .Changes = { &change, 1 } };
        Schedule.RunZoneResidency(residency);
    }

    void StopLogic(StoragePartitionId zone) { Residency(ZoneResidencyChangeKind::ParticipationChanged, zone); }
    void StartLogic(StoragePartitionId zone)
    {
        Residency(ZoneResidencyChangeKind::ParticipationChanged, zone, ZoneId{ 1 }, ZoneParticipation{ .Logic = true });
    }

    VerbAdmission SetEnabled(EntityId entity, std::string_view binding, bool enabled)
    {
        VerbInvocation request;
        AuthoredArguments arguments(2);
        arguments.Set(0, AuthoredValue::Entity(entity));
        arguments.Set(1, AuthoredValue::String(std::string(binding)));
        request.Arguments = &arguments;
        return CallGeneratedVerb(*Operations,
                                 enabled ? AuthoredApiDefinition<ResponseOperations>::Name_Enable
                                         : AuthoredApiDefinition<ResponseOperations>::Name_Disable,
                                 request)
            .Status;
    }

    LoggingProvider Logging;
    const CapturedLog* Lines = nullptr;

    [[nodiscard]] std::vector<std::string> Written() const { return Lines->From("ResponsesSystem"); }
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    ConsoleRegistry Console;
    World WorldState;
    StoragePartitionSet Logic;
    EngineSchedule Schedule;
    FixedSimulationLoop Loop{ 0.1 };
    ZoneStateStore* ZoneState = nullptr;
    GameplayTagRegistry* Tags = nullptr;
    GameplayTagId Red;
    GameplayTagId Charge;
    GameplayTagId Strong;
    GameplayTagId Default;
    VerbRegistry* Verbs = nullptr;
    std::unique_ptr<VerbDispatcher> Dispatcher;
    std::unique_ptr<AuthoredEventDispatcher> Events;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    std::vector<RecordedCall> Calls;
    std::unique_ptr<RecordingOperation> Record;
    std::unique_ptr<RecordingOperation> Second;
    std::unique_ptr<RecordingOperation> Refuse;
    StrikingOperation Strike;
    std::unique_ptr<ResponseOperations> Operations;
    std::unique_ptr<RedQuery> RedAnswer;
    std::vector<VerbBindingToken> Tokens;
    AuthoredApiBindings ResponseVerbs;
    AuthoredQueryBindingToken QueryToken;
    std::unique_ptr<StacksQuery> StacksAnswer;
    AuthoredQueryBindingToken StacksToken;
    ReachQuery Reach;
    AuthoredQueryBindingToken ReachToken;
    OneMoreQuery OneMore;
    AuthoredQueryBindingToken OneMoreToken;
    SensorOverlaps* Overlaps = nullptr;
    ResponsesSystem* System = nullptr;
    std::uint64_t TickIndex = 0;
};
} // namespace

// ---------------------------------------------------------------------------
// Sensor volumes: the first producer, unchanged in what a mapper sees.
// ---------------------------------------------------------------------------

TEST_F(ResponsesFixture, EnterRunsTheSequenceAtThePassAfterTheSampleWithProvenance)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator);
    const EntityId activator = WorldState.CreateEntity();

    Sample({ { volume, activator } });
    EXPECT_TRUE(Calls.empty()) << "a sequence ran inside the physics sample";
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, activator);
    EXPECT_EQ(Calls[0].Producer, volume);
    EXPECT_EQ(Calls[0].Instigator, activator) << "the sensor event names its activator as instigator";
    EXPECT_EQ(Calls[0].Tick, TickIndex);

    // Staying inside is not entering again.
    Step({ { volume, activator } });
    Step({ { volume, activator } });
    EXPECT_EQ(Calls.size(), 1u);
}

TEST_F(ResponsesFixture, AnExitAnswersForOccupantsThatAreGone)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorExited>, kRecordSelf);
    const EntityId destroyed = WorldState.CreateEntity();
    Step({ { volume, destroyed } });
    WorldState.DestroyEntity(destroyed);
    Step({});
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, volume);

    Overlaps->Seed({ volume, EntityId{} });
    Overlaps->Begin();
    Overlaps->ResumeIf([](SensorPair) { return true; });
    ASSERT_TRUE(Overlaps->Commit(TickIndex));
    Tick();
    EXPECT_EQ(Calls.size(), 2u) << "an exit with no activator was not answered";
}

// The level this is for: a counter up on Enter and down on Exit, where who is counted can be destroyed inside.
TEST_F(ResponsesFixture, AFilteredCounterReturnsToNothingWhenWhoItCountsIsDestroyedInside)
{
    const EntityId volume =
        Place(Bindings({ Binding("in", kAuthoredEventName<SensorEntered>, kRecordSelf), Binding("out", kAuthoredEventName<SensorExited>, kSecondSelf) }));
    WorldState.AddComponent<LocalTransform>(volume, LocalTransform{});
    WorldState.AddComponent<Collider>(volume, Collider{ .IsTrigger = true });
    WorldState.AddComponent<SensorFilter>(volume, SensorFilter{ .Only = Red });
    const auto stand = [&](bool isRed) {
        const EntityId entity = WorldState.CreateEntity();
        GameplayTagContainer tags;
        if (isRed)
            tags.Grant(Red);
        WorldState.AddComponent<GameplayTagContainer>(entity, tags);
        WorldState.AddComponent<LocalTransform>(entity, LocalTransform{});
        WorldState.AddComponent<CharacterController>(entity, CharacterController{});
        return entity;
    };
    EngineSchedule steps;
    RegisterPhysics(steps);
    steps.Init();
    const auto stepThenPass = [&] {
        PhysicsContext physics{ Config, Runtime, { 0.1, TickIndex }, WorldState, Logic, nullptr };
        steps.RunPhysics(physics);
        Tick();
    };
    const EntityId red = stand(true);
    const EntityId other = stand(false);
    stepThenPass();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Verb, "test.record");
    WorldState.DestroyEntity(other);
    WorldState.DestroyEntity(red);
    stepThenPass();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[1].Verb, "test.second");
    steps.Shutdown();
}

TEST_F(ResponsesFixture, PairsRefusedPastTheCapacityAreWarnedOfOnce)
{
    std::vector<SensorSeed> seeds;
    for (std::uint64_t index = 0; index <= Overlaps->Capacity(); ++index)
        seeds.push_back({ PersistentEntityId{ 1 }, PersistentEntityId{ index + 2 } });
    Overlaps->Await(seeds);
    Tick();
    Tick();
    EXPECT_EQ(Lines->Count("1 occupied sensor pairs were past the capacity"), 1u);
}

TEST_F(ResponsesFixture, AFastCrossingStillEntersAndExits)
{
    const EntityId enter = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator);
    const EntityId exit = PlaceSensor(kAuthoredEventName<SensorExited>, kRecordActivator);
    const EntityId activator = WorldState.CreateEntity();

    // A cast through both volumes with neither endpoint inside.
    Overlaps->Begin();
    ASSERT_TRUE(Overlaps->Observe({ enter, activator }, false));
    ASSERT_TRUE(Overlaps->Observe({ exit, activator }, false));
    ASSERT_TRUE(Overlaps->Commit(TickIndex));
    Tick();

    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Producer, enter);
    EXPECT_EQ(Calls[1].Producer, exit);
}

TEST_F(ResponsesFixture, ExitRunsWhenTheActivatorLeaves)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorExited>, kRecordActivator);
    const EntityId activator = WorldState.CreateEntity();

    Step({ { volume, activator } });
    Step({ { volume, activator } });
    EXPECT_TRUE(Calls.empty());
    Step({});
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, activator);
}

// Stay is answered every sample inside, entry included; an instigator's
// cooldown sets the cadence. Coming back inside the cooldown does not run
// again -- the one place this differs from the old stay interval, which reset
// on re-entry.
TEST_F(ResponsesFixture, StayRunsOnEntryThenOncePerCooldownForEachActivator)
{
    // Ticks are a tenth of a second: every 0.3 s is every third pass.
    const EntityId volume =
        PlaceSensor(kAuthoredEventName<SensorStayed>, kRecordActivator, R"("cooldown": 0.3, "cooldown_scope": "instigator")");
    const EntityId activator = WorldState.CreateEntity();

    for (int i = 0; i < 7; ++i)
        Step({ { volume, activator } });
    EXPECT_EQ(Calls.size(), 3u) << "entry, then two cooldowns";

    Step({});
    Step({ { volume, activator } });
    EXPECT_EQ(Calls.size(), 3u) << "re-entry inside the cooldown ran";
    Step({ { volume, activator } });
    EXPECT_EQ(Calls.size(), 4u);
}

TEST_F(ResponsesFixture, ManyActivatorsRunInIdentityOrderAndCommandsInAuthoredOrder)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "activator"}}},
        {"verb": "test.second", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId first = WorldState.CreateEntity();
    const EntityId second = WorldState.CreateEntity();

    Step({ { volume, second }, { volume, first } });

    ASSERT_EQ(Calls.size(), 4u);
    const EntityId earlier = first < second ? first : second;
    const EntityId later = first < second ? second : first;
    EXPECT_EQ(Calls[0].Target, earlier);
    EXPECT_EQ(Calls[0].Verb, "test.record");
    EXPECT_EQ(Calls[1].Target, earlier);
    EXPECT_EQ(Calls[1].Verb, "test.second");
    EXPECT_EQ(Calls[2].Target, later);
    EXPECT_EQ(Calls[3].Target, later);
}

TEST_F(ResponsesFixture, AFailedCommandContinuesOrStopsAsItsPolicySays)
{
    const EntityId continues = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.refuse", "arguments": {"target": {"port": "activator"}}},
        {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId stops = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.refuse", "arguments": {"target": {"port": "activator"}}, "on_failure": "stop"},
        {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId activator = WorldState.CreateEntity();

    Step({ { continues, activator } });
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[1].Verb, "test.record");

    Calls.clear();
    Step({});
    Step({ { stops, activator } });
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Verb, "test.refuse");
    EXPECT_EQ(System->Stats().Failed, 2u);
}

TEST_F(ResponsesFixture, ACommandThatIsRefusedRunsTheCommandsItHasForThatThenGoesOnOrStops)
{
    const auto refused = [](std::string_view policy) {
        return std::string(R"({"commands": [
            {"verb": "test.refuse", "arguments": {"target": {"port": "activator"}})") + std::string(policy) + R"(,
             "on_refused": {"*": [
                {"verb": "test.second", "arguments": {"target": {"port": "self"}, "amount": 1}},
                {"verb": "test.second", "arguments": {"target": {"port": "self"}, "amount": 2}}]}},
            {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})";
    };
    const EntityId goesOn = PlaceSensor(kAuthoredEventName<SensorEntered>, refused(""));
    const EntityId stops = PlaceSensor(kAuthoredEventName<SensorEntered>, refused(R"(, "on_failure": "stop")"));
    const EntityId activator = WorldState.CreateEntity();

    Step({ { goesOn, activator } });
    ASSERT_EQ(Calls.size(), 4u);
    EXPECT_EQ(Calls[1].Verb, "test.second");
    EXPECT_DOUBLE_EQ(Calls[1].Amount, 1.0);
    EXPECT_DOUBLE_EQ(Calls[2].Amount, 2.0);
    EXPECT_EQ(Calls[3].Verb, "test.record");

    Calls.clear();
    Step({});
    Step({ { stops, activator } });
    ASSERT_EQ(Calls.size(), 3u);
    EXPECT_EQ(Calls[2].Verb, "test.second");
}

TEST_F(ResponsesFixture, AResponseChoosesBetweenCommandsAndAnnounces)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"if": {"query": "test.is_red", "arguments": {"target": {"port": "activator"}}},
         "then": [{"announce": "test.used", "at": {"port": "self"}}],
         "else": [{"verb": "test.second", "arguments": {"target": {"port": "activator"}}}]},
        {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    (void)Place(Bindings({ R"("heard": {"on": "test.used", "from": "anywhere", "sequence": {"commands": [
        {"verb": "test.second", "arguments": {"target": {"port": "user"}, "amount": 9}}]}})" }));
    const EntityId plain = WorldState.CreateEntity();
    const EntityId red = WorldState.CreateEntity();
    GameplayTagContainer tags;
    tags.Grant(Red);
    WorldState.AddComponent<GameplayTagContainer>(red, tags);

    Step({ { volume, plain } });
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Verb, "test.second");

    Calls.clear();
    Step({ { volume, plain }, { volume, red } });
    ASSERT_EQ(Calls.size(), 1u) << "what it announced is answered at a later pass";
    EXPECT_EQ(Calls[0].Verb, "test.record");
    Tick();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[1].Target, red) << "whoever caused the response is the event's instigator";
    EXPECT_DOUBLE_EQ(Calls[1].Amount, 9.0);
}

TEST_F(ResponsesFixture, AnIfThatDoesNotResolveGoesNeitherWay)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"if": {"any": [{"query": "test.is_rde"}, {"query": "test.is_red", "arguments": {"target": {"port": "activator"}}}]},
         "then": [{"verb": "test.second", "arguments": {"target": {"port": "activator"}}}],
         "else": [{"verb": "test.second", "arguments": {"target": {"port": "activator"}}}]},
        {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    Step({ { volume, WorldState.CreateEntity() } });
    ASSERT_EQ(Calls.size(), 1u) << "a misspelling is not an answer";
    EXPECT_EQ(Calls[0].Verb, "test.record");
}

TEST_F(ResponsesFixture, AnUnknownVerbFailsItsCommandAndTheRestStillRun)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.missing", "arguments": {"target": {"port": "activator"}}},
        {"verb": "test.record", "arguments": {"target": {"port": "nowhere"}}},
        {"verb": "test.record", "arguments": {"target": {"port": "activator"}, "amount": 2}}]})");
    const EntityId activator = WorldState.CreateEntity();

    Step({ { volume, activator } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_DOUBLE_EQ(Calls[0].Amount, 2.0);
    EXPECT_EQ(System->Stats().Failed, 2u);
    const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const VerbSequenceKey sequence = definitions.Sets.Bindings(StateOf(volume).Set).front().Sequence;
    const std::span<const std::string> diagnostics = definitions.Sequences.Diagnostics(sequence);
    ASSERT_EQ(diagnostics.size(), 2u);
    EXPECT_NE(diagnostics[0].find("test.missing"), std::string::npos);
    EXPECT_NE(diagnostics[1].find("nowhere"), std::string::npos);
}

TEST_F(ResponsesFixture, OnceConsumesTheBindingAndTheEntityStays)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, R"("once": true)");
    const EntityId first = WorldState.CreateEntity();
    const EntityId second = WorldState.CreateEntity();

    Step({ { volume, first }, { volume, second } });

    EXPECT_EQ(Calls.size(), 1u) << "a once binding ran for a second activator in its own pass";
    EXPECT_TRUE(WorldState.IsAlive(volume)) << "running once ended the entity";
    EXPECT_EQ(StateOf(volume).Consumed, 1u);

    Step({});
    Step({ { volume, first } });
    EXPECT_EQ(Calls.size(), 1u);
}

TEST_F(ResponsesFixture, ABindingCooldownHoldsEveryoneAndAnInstigatorCooldownOnlyThatOne)
{
    const EntityId shared = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, R"("cooldown": 0.5)");
    const EntityId own =
        PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, R"("cooldown": 0.5, "cooldown_scope": "instigator")");
    const EntityId a = WorldState.CreateEntity();
    const EntityId b = WorldState.CreateEntity();

    Step({ { shared, a }, { own, a } });
    ASSERT_EQ(Calls.size(), 2u);
    Calls.clear();

    // B arrives while A's activation cools: only the per-instigator binding runs.
    Step({ { shared, a }, { shared, b }, { own, a }, { own, b } });
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Producer, own);
    EXPECT_EQ(Calls[0].Target, b);
    Calls.clear();

    // A re-enters after its cooldown: both run again.
    for (int i = 0; i < 5; ++i)
        Step({});
    Step({ { shared, a }, { own, a } });
    EXPECT_EQ(Calls.size(), 2u);
}

TEST_F(ResponsesFixture, ADisabledBindingWaitsForEnable)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, R"("enabled": false)");
    const EntityId activator = WorldState.CreateEntity();
    EXPECT_EQ(StateOf(volume).Disabled, 1u) << "authored disabled did not load disabled";

    Step({ { volume, activator } });
    EXPECT_TRUE(Calls.empty());

    EXPECT_EQ(SetEnabled(volume, "b", true), VerbAdmission::Accepted);
    EXPECT_EQ(StateOf(volume).Disabled, 0u);
    EXPECT_EQ(SetEnabled(volume, "missing", true), VerbAdmission::InvalidArguments);

    Step({ { volume, activator } });
    EXPECT_TRUE(Calls.empty()) << "enabling ran for an activator already inside";
    Step({});
    Step({ { volume, activator } });
    EXPECT_EQ(Calls.size(), 1u);
}

TEST_F(ResponsesFixture, ConditionsFilterTheActivatorByComponentTagAndQuery)
{
    const EntityId byTag = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"entity": "activator", "has": ["sencha.gameplay_tag_container"], "tags": {"all": ["Test.Red"]}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId byQuery = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"query": "test.is_red", "arguments": {"target": {"port": "activator"}}, "expect": false}],
        "commands": [{"verb": "test.second", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId red = WorldState.CreateEntity();
    GameplayTagContainer tags;
    tags.Grant(Red);
    WorldState.AddComponent<GameplayTagContainer>(red, tags);
    const EntityId plain = WorldState.CreateEntity();
    WorldState.AddComponent<GameplayTagContainer>(plain, GameplayTagContainer{});
    const EntityId bare = WorldState.CreateEntity();

    Step({ { byTag, red }, { byTag, plain }, { byTag, bare }, { byQuery, red }, { byQuery, plain } });

    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Verb, "test.record");
    EXPECT_EQ(Calls[0].Target, red);
    EXPECT_EQ(Calls[1].Verb, "test.second");
    EXPECT_EQ(Calls[1].Target, plain);
    EXPECT_EQ(System->Stats().Gated, 3u);
}

TEST_F(ResponsesFixture, ANumberConditionHoldsWithinItsBoundsInclusive)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"query": "test.stacks", "arguments": {"target": {"port": "activator"}},
                        "require": {"min": 2, "max": 4}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const auto carrying = [&](std::uint16_t stacks) {
        const EntityId entity = WorldState.CreateEntity();
        GameplayTagContainer tags;
        if (stacks > 0)
            tags.Grant(Red, stacks);
        WorldState.AddComponent<GameplayTagContainer>(entity, tags);
        return entity;
    };
    const EntityId none = carrying(0);
    const EntityId two = carrying(2);
    const EntityId four = carrying(4);
    const EntityId five = carrying(5);

    Step({ { volume, none }, { volume, two }, { volume, four }, { volume, five } });

    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Target, two);
    EXPECT_EQ(Calls[1].Target, four);
}

TEST_F(ResponsesFixture, AValueIsComparedWithAConstantOrWithAnotherValue)
{
    struct Row
    {
        const char* Conditions;
        const char* Passes;
    };
    // Parted twice each: dropped at 2, then torn away at 6.
    const Row rows[] = {
        { R"([{"value": {"port": "reason"}, "equals": {"const": "torn"}}])", "torn" },
        { R"([{"value": {"port": "reason"}, "not_equals": {"const": "torn"}}])", "dropped" },
        { R"([{"value": {"port": "distance"}, "above": 2}])", "torn" },
        { R"([{"value": {"port": "distance"}, "at_least": 2, "below": 6}])", "dropped" },
        { R"([{"value": {"query": "test.reach", "member": "distance"}, "below": {"port": "distance"}}])", "torn" },
        { R"([{"value": {"port": "distance", "scale": 0.5}, "equals": 1}])", "dropped" },
        { R"([{"any": [{"value": {"port": "reason"}, "equals": {"const": "torn"}},
                       {"value": {"port": "distance"}, "below": 3}]}])", "dropped torn" },
        { R"([{"not": {"any": [{"value": {"port": "reason"}, "equals": {"const": "torn"}},
                               {"value": {"port": "reason"}, "equals": {"const": "linked"}}]}}])", "dropped" },
        { R"([{"all": [{"value": {"port": "reason"}, "equals": {"const": "torn"}},
                       {"not": {"value": {"port": "distance"}, "above": 5}}]}])", "" },
    };
    for (const Row& row : rows)
    {
        SCOPED_TRACE(row.Conditions);
        const EntityId prop = Place(Bindings({ Binding("b", "test.parted", std::string(R"({"conditions": )") + row.Conditions
            + R"(, "commands": [{"verb": "test.record", "arguments": {"target": {"port": "self"}, "amount": {"port": "distance"}}}]})") }));
        const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
        Tick();
        Calls.clear();
        ASSERT_TRUE(Announce(prop, TestParted{ "dropped", 2.0 }));
        Tick();
        ASSERT_TRUE(Announce(prop, TestParted{ "torn", 6.0 }));
        Tick();

        EXPECT_TRUE(definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(prop).Set).front().Sequence).empty());
        std::string passed;
        for (const RecordedCall& call : Calls)
            passed += std::string(passed.empty() ? "" : " ") + (call.Amount == 2.0 ? "dropped" : "torn");
        EXPECT_EQ(passed, row.Passes);
    }
}

TEST_F(ResponsesFixture, APlacedEntityIsAskedAboutAndCompared)
{
    const PersistentEntityId identity{ 0xc4e57 };
    const EntityId keeper = WorldState.CreateEntity();
    GameplayTagContainer tags;
    tags.Grant(Red);
    WorldState.AddComponent<GameplayTagContainer>(keeper, tags);
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"query": "test.is_red", "arguments": {"target": {"entity": "00000000000c4e57"}}},
                       {"value": {"port": "activator"}, "not_equals": {"entity": "00000000000c4e57"}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId early = WorldState.CreateEntity();
    const EntityId late = WorldState.CreateEntity();

    Step({ { volume, early } });
    WorldState.AddComponent<PersistentIdComponent>(keeper, PersistentIdComponent{ identity });
    Step({ { volume, keeper }, { volume, late } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, late) << "not before the keeper is here, and never the keeper";
}

TEST_F(ResponsesFixture, AConditionThatCouldNeverHoldIsRefusedWhenItCompiles)
{
    struct Row
    {
        const char* Condition;
        const char* Says;
    };
    const Row rows[] = {
        { R"({"value": {"port": "reason"}, "above": {"const": "torn"}})", "only numbers" },
        { R"({"value": {"port": "reason"}, "equals": {"const": "stolen"}})", "stolen" },
        { R"({"value": {"port": "reason"}, "equals": {"port": "distance"}})", "different kinds" },
        { R"({"value": {"port": "cause"}, "equals": 1})", "no port 'cause'" },
        { R"({"value": 3, "equals": 3})", "compare it with a constant" },
        { R"({"not": {"tag": "reason", "tags": {"any": ["Test.Red"]}}})", "not a gameplay tag" },
    };
    for (const Row& row : rows)
    {
        SCOPED_TRACE(row.Condition);
        const EntityId prop = Place(Bindings({ Binding("b", "test.parted",
            std::string(R"({"conditions": [)") + row.Condition
                + R"(], "commands": [{"verb": "test.record", "arguments": {"target": {"port": "self"}}}]})") }));
        Tick();
        Calls.clear();
        (void)Announce(prop, TestParted{ "torn", 6.0 });
        Tick();

        EXPECT_TRUE(Calls.empty());
        const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
        const auto problems =
            definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(prop).Set).front().Sequence);
        ASSERT_FALSE(problems.empty());
        EXPECT_NE(problems.front().find(row.Says), std::string::npos) << problems.front();
    }
}

TEST(VerbSequenceReading, ConditionsNestToTheLimitAndNoFurther)
{
    const auto read = [](std::size_t groups, std::vector<std::string>& errors) {
        std::string condition = R"({"value": {"port": "x"}, "equals": 1})";
        for (std::size_t i = 0; i < groups; ++i)
            condition = R"({"not": )" + condition + "}";
        VerbSequenceDesc desc;
        std::vector<AssetRef> dependencies;
        return ReadVerbSequence(Json(R"({"conditions": [)" + condition + R"(], "commands": []})"), desc, dependencies,
                                errors);
    };
    std::vector<std::string> errors;
    EXPECT_TRUE(read(kAuthoredConditionDepth - 1, errors)) << errors.front();
    EXPECT_FALSE(read(kAuthoredConditionDepth, errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("nest"), std::string::npos) << errors.front();
}

TEST(VerbSequenceReading, AConditionIsRefusedForAMisspelledMemberOrNoComparison)
{
    for (const char* condition : { R"({"value": {"port": "x"}})", R"({"value": {"port": "x"}, "equal": 1})",
                                   R"({"all": []})", R"({"any": {"value": 1}})", R"({"not": []})", R"({"none": []})",
                                   R"({"entity": "x", "tags": {"al": ["A"]}})",
                                   R"({"value": {"query": "q", "member": 3}, "equals": 1})" })
    {
        SCOPED_TRACE(condition);
        VerbSequenceDesc desc;
        std::vector<AssetRef> dependencies;
        std::vector<std::string> errors;
        EXPECT_FALSE(ReadVerbSequence(Json(std::string(R"({"conditions": [)") + condition + R"(], "commands": []})"),
                                      desc, dependencies, errors));
        EXPECT_FALSE(errors.empty());
    }
}

TEST_F(ResponsesFixture, ACounterGatesAResponseThroughItsBounds)
{
    const GameplayTagId defeated = *Tags->RegisterTag("Boss.Warden.Defeated");
    {
        VerbRegistrationScope verbs(*Verbs, "counters");
        AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(WorldState), "counters");
        DeclareAuthoredApi<CounterOperations>(&verbs, &queries);
        ASSERT_TRUE(CommitTogether(verbs, queries));
    }
    CounterOperations counters(WorldState, Logging.GetLogger<CounterOperations>(), nullptr);
    AuthoredApiBindings counter = BindAuthoredApi(nullptr, Queries.get(), counters);
    const EntityId door = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"query": "counter.value", "arguments": {"name": {"tag": "Boss.Warden.Defeated"}},
                        "require": {"min": 1}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId early = WorldState.CreateEntity();
    const EntityId late = WorldState.CreateEntity();

    Step({ { door, early } });
    (void)WriteCounter(WorldState, defeated, EntityId{}, 2);
    Step({ { door, late } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, late) << "a bound left out is open: two meets at least one";
    counter.Reset();
}

TEST_F(ResponsesFixture, ABoundsBlockWithOnlyAMaximumAdmitsZero)
{
    const GameplayTagId alarms = *Tags->RegisterTag("Alarm.Raised");
    {
        VerbRegistrationScope verbs(*Verbs, "counters");
        AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(WorldState), "counters");
        DeclareAuthoredApi<CounterOperations>(&verbs, &queries);
        ASSERT_TRUE(CommitTogether(verbs, queries));
    }
    CounterOperations counters(WorldState, Logging.GetLogger<CounterOperations>(), nullptr);
    AuthoredApiBindings counter = BindAuthoredApi(nullptr, Queries.get(), counters);
    const EntityId door = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"query": "counter.value", "arguments": {"name": {"tag": "Alarm.Raised"}},
                        "require": {"max": 5}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId quiet = WorldState.CreateEntity();
    const EntityId loud = WorldState.CreateEntity();

    Step({ { door, quiet } });
    (void)WriteCounter(WorldState, alarms, EntityId{}, 6);
    Step({ { door, loud } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, quiet) << "a bound left out is open: zero meets at most five";
    counter.Reset();
}

TEST_F(ResponsesFixture, ANumberConditionWithoutBoundsIsRefusedWhenItCompiles)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"query": "test.stacks", "arguments": {"target": {"port": "activator"}}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");

    Step({ { volume, WorldState.CreateEntity() } });

    EXPECT_TRUE(Calls.empty());
    const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const auto diagnostics =
        definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(volume).Set).front().Sequence);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_NE(diagnostics[0].find("'require' says which"), std::string::npos) << diagnostics[0];
}

TEST_F(ResponsesFixture, AValueMayBeGivenInTheEntitysFrameAndScaled)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.record", "arguments": {
            "target": {"port": "activator"},
            "amount": {"const": 2, "scale": 3},
            "direction": {"const": [0, 0, 1], "frame": "self", "scale": 2}}}]})");
    // Turned a quarter about up: its forward (+Z) is world +X.
    WorldTransform pose;
    pose.Value.Rotation = Quatf::FromAxisAngle(Vec3d(0.0f, 1.0f, 0.0f), 1.57079633f);
    WorldState.AddComponent<WorldTransform>(volume, pose);
    const EntityId activator = WorldState.CreateEntity();

    Step({ { volume, activator } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_DOUBLE_EQ(Calls[0].Amount, 6.0);
    EXPECT_NEAR(Calls[0].Direction.Components[0], 2.0, 1e-5);
    EXPECT_NEAR(Calls[0].Direction.Components[1], 0.0, 1e-5);
    EXPECT_NEAR(Calls[0].Direction.Components[2], 0.0, 1e-5);
}

// An activator is payload, captured with the occurrence: one that ends before
// the pass reaches the response as a stale id. A condition on it fails, which
// is what keeps a bumper from launching what is gone; a verb handed it refuses.
TEST_F(ResponsesFixture, AnActivatorThatEndsBeforeThePassFailsConditionsOnIt)
{
    const EntityId guarded = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"entity": "activator"}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    const EntityId activator = WorldState.CreateEntity();

    Sample({ { guarded, activator } });
    WorldState.DestroyEntity(activator);
    const EntityId reused = WorldState.CreateEntity();
    Tick();

    EXPECT_TRUE(Calls.empty());
    EXPECT_EQ(System->Stats().Gated, 1u);
    EXPECT_NE(reused, activator) << "the stale id must not name the entity that reused its slot";
}

TEST_F(ResponsesFixture, WhatADormantZoneAdmittedRunsOnceItWakes)
{
    const StoragePartitionId zone{ 7 };
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, {}, zone);
    const EntityId activator = WorldState.CreateEntity();

    // The zone does not participate in logic this pass.
    Step({ { volume, activator } });
    EXPECT_TRUE(Calls.empty());
    EXPECT_EQ(System->Pending(), 0u) << "it takes room in the queue from zones that run";
    EXPECT_EQ(System->Stats().Abandoned, 0u);

    Logic.Add(zone);
    Step({ { volume, activator } });
    ASSERT_EQ(Calls.size(), 1u) << "what happened as the zone fell asleep was lost";
    EXPECT_EQ(Calls[0].Target, activator);
    Step({ { volume, activator } });
    EXPECT_EQ(Calls.size(), 1u);
}

TEST_F(ResponsesFixture, AClientRunsNothing)
{
    WorldState.AddResource<SimulationAuthority>().Authoritative = false;
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator);
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }));
    const EntityId activator = WorldState.CreateEntity();

    Step({ { volume, activator } });
    EXPECT_EQ(Announce(target, TestStruck{ activator, Charge, {} }), 0u) << "a client admitted an announcement";
    Tick();
    EXPECT_TRUE(Calls.empty());
    EXPECT_EQ(System->Pending(), 0u);

    // Becoming the authority later does not replay what the client saw.
    WorldState.GetResource<SimulationAuthority>().Authoritative = true;
    Step({ { volume, activator } });
    EXPECT_TRUE(Calls.empty());
}

TEST_F(ResponsesFixture, AnInteractionRunsTheVolumesTheActivatorStandsIn)
{
    const EntityId inside = PlaceSensor(kAuthoredEventName<SensorInteracted>, kRecordActivator);
    const EntityId elsewhere = PlaceSensor(kAuthoredEventName<SensorInteracted>, kRecordActivator);
    const EntityId activator = WorldState.CreateEntity();
    const EntityId other = WorldState.CreateEntity();

    Step({ { inside, activator }, { elsewhere, other } });
    EXPECT_TRUE(Calls.empty()) << "standing in an interaction volume activated it";

    VerbInvocation request;
    AuthoredArguments arguments(1);
    arguments.Set(0, AuthoredValue::Entity(activator));
    request.Arguments = &arguments;
    EXPECT_EQ(CallGeneratedVerb(*Operations, AuthoredApiDefinition<ResponseOperations>::Name_Interact, request).Status, VerbAdmission::Accepted);
    Step({ { inside, activator }, { elsewhere, other } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Producer, inside);
    EXPECT_EQ(Calls[0].Target, activator);
}

TEST_F(ResponsesFixture, ActivationsPastTheBudgetWaitForTheNextPassInOrder)
{
    System->SetCommandBudget(2);
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator);
    std::vector<EntityId> activators;
    for (int i = 0; i < 5; ++i)
        activators.push_back(WorldState.CreateEntity());

    Overlaps->Begin();
    for (const EntityId activator : activators)
        ASSERT_TRUE(Overlaps->Observe({ volume, activator }, true));
    ASSERT_TRUE(Overlaps->Commit(TickIndex));
    Tick();
    EXPECT_EQ(Calls.size(), 2u);
    EXPECT_EQ(System->Pending(), 3u);
    Tick();
    Tick();
    ASSERT_EQ(Calls.size(), 5u);
    for (std::size_t i = 0; i < activators.size(); ++i)
        EXPECT_EQ(Calls[i].Target, activators[i]);
    EXPECT_EQ(System->Stats().Refused, 0u) << "the budget dropped admitted work";
}

TEST_F(ResponsesFixture, ASetKeyIsAValueThatSurvivesCopiesOfTheComponent)
{
    const std::string text = Bindings({ Binding("b", kAuthoredEventName<SensorEntered>, kRecordActivator) });
    const EntityId a = Place(text);
    const EntityId b = Place(text);
    EXPECT_EQ(StateOf(a).Set, StateOf(b).Set) << "entities authored alike did not share one set";
    EXPECT_EQ(ResponseDefinitionsOf(WorldState).Sets.Size(), 1u);

    // The component's bytes, kept as an undo step keeps them, outlive a change
    // to its bindings and the end of every other holder.
    const Responses kept = StateOf(a);
    ASSERT_TRUE(SetResponseBindings(WorldState, a, EmptyResponseBindings()));
    WorldState.DestroyEntity(b);
    *WorldState.TryGet<Responses>(a) = kept;
    const JsonValue* restored = ResponseBindingsSource(WorldState, a);
    ASSERT_NE(restored, nullptr) << "a restored key resolved to nothing";
    EXPECT_EQ(JsonStringify(*restored), JsonStringify(Json(text)));
}

TEST_F(ResponsesFixture, ADataAssetThatArrivesLaterResolvesTheCommandNamingIt)
{
    {
        VerbRegistrationScope scope(*Verbs, "data");
        VerbDefinition use;
        use.Name = "test.use";
        DataFieldSchema thing = MakeDataField(DataFieldKind::DataAssetRef, "thing", "Thing");
        thing.Reference.DataSubtype = "test.thing";
        use.Arguments.Children.push_back(std::move(thing));
        (void)scope.Declare(std::move(use));
        ASSERT_TRUE(scope.Commit());
    }
    VerbSequenceStore& store = ResponseDefinitionsOf(WorldState).Sequences;
    const VerbSequenceKey key = store.Intern(Json(R"({"commands": [
        {"verb": "test.use", "arguments": {"thing": {"data": "asset://data/thing.sdata"}}}]})"));
    DataAssetCache cache;

    store.Revalidate(WorldState);
    const CompiledVerbSequence* before = store.Resolve(key, WorldState, nullptr, &cache);
    ASSERT_NE(before, nullptr);
    EXPECT_EQ(before->Table.Steps.front().Body, nullptr) << "a command compiled against an asset that was not resident";
    const std::uint64_t compiles = store.CompileCount();
    (void)store.Resolve(key, WorldState, nullptr, &cache);
    EXPECT_EQ(store.CompileCount(), compiles) << "nothing moved, and the sequence compiled again";

    const DataAssetHandle thing =
        cache.Register("asset://data/thing.sdata", "test.thing", std::make_shared<const int>(1));
    ASSERT_TRUE(thing.IsValid());
    const CompiledVerbSequence* after = store.Resolve(key, WorldState, nullptr, &cache);
    ASSERT_NE(after, nullptr);
    EXPECT_NE(after->Table.Steps.front().Body, nullptr) << "the asset arrived and the sequence did not compile again";
}

TEST_F(ResponsesFixture, WhatBindingsNameStaysLoadedWhileAnEntityCarriesThem)
{
    for (const std::string_view reference : { "data", "asset" })
    {
        SCOPED_TRACE(reference);
        LoadedEffect effect(WorldState);
        const std::string bindings = Bindings({ Binding("b", "test.used", NamesTheEffect(reference)) });
        const EntityId first = Place(bindings);
        const EntityId second = Place(bindings);
        effect.FinishLoading();
        EXPECT_TRUE(effect.IsLoaded()) << "the loader let go, and what the entity's response names went with it";

        WorldState.DestroyEntity(first);
        EXPECT_TRUE(effect.IsLoaded()) << "another entity still carries the same bindings";
        ASSERT_TRUE(SetResponseBindings(WorldState, second, Json(Bindings({
            Binding("other", "test.used", NamesTheEffect(reference)) }))));
        EXPECT_TRUE(effect.IsLoaded()) << "the bindings that took their place name it too";
        ASSERT_TRUE(SetResponseBindings(WorldState, second, EmptyResponseBindings()));
        EXPECT_FALSE(effect.IsLoaded());
    }
}

TEST_F(ResponsesFixture, AWaitingResponseKeepsWhatItNamesLoadedPastItsEntity)
{
    LoadedEffect effect(WorldState);
    const EntityId barrel = Place(Bindings({ Binding("b", "test.used", NamesTheEffect()) }));
    effect.FinishLoading();

    ASSERT_EQ(Announce(barrel, TestUsed{ barrel }), 1u);
    WorldState.DestroyEntity(barrel);
    EXPECT_TRUE(effect.IsLoaded()) << "the response has yet to run";
    Tick();
    EXPECT_FALSE(effect.IsLoaded());
}

// The waiting response reads the definitions as it goes, which only a sanitizer sees fail.
TEST(ResponseMemoryLifetime, AWorldMayEndWithAResponseStillWaiting)
{
    World world;
    ResponseMemory& memory = ResponseMemoryOf(world);
    WaitingResponse waiting;
    waiting.Assets = Owned<ResponseSetKey>(&ResponseDefinitionsOf(world).Assets, ResponseSetKey{ 1 });
    memory.Waiting.push_back(std::move(waiting));
}

TEST_F(ResponsesFixture, WhatLoadsAfterTheFirstEntityIsHeldByTheNext)
{
    const std::string bindings = Bindings({ Binding("b", "test.used", NamesTheEffect()) });
    const EntityId early = Place(bindings);
    LoadedEffect effect(WorldState);
    const EntityId late = Place(bindings);
    effect.FinishLoading();
    EXPECT_TRUE(effect.IsLoaded());
    WorldState.DestroyEntity(late);
    EXPECT_TRUE(effect.IsLoaded()) << "one hold for the bindings, whoever took it";
    WorldState.DestroyEntity(early);
    EXPECT_FALSE(effect.IsLoaded());
}

TEST_F(ResponsesFixture, AValueMayBeAQuerysAnswerOrOneMemberOfIt)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.record", "arguments": {
            "target": {"port": "activator"},
            "amount": {"query": "test.reach", "member": "distance", "scale": 2}}}]})");
    const EntityId activator = WorldState.CreateEntity();

    Step({ { volume, activator } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_DOUBLE_EQ(Calls[0].Amount, 9.0);
}

TEST_F(ResponsesFixture, WhatAMistypedConditionGuardsDoesNotRun)
{
    const EntityId actor = WorldState.CreateEntity();
    GameplayTagContainer tags;
    tags.Grant(Red);
    WorldState.AddComponent<GameplayTagContainer>(actor, tags);
    for (const char* conditions :
         { R"([{"entity": "activator", "tags": {"any": ["Test.Red"], "All": ["Test.Red"]}}])", R"([{"any": []}])",
           R"([{"not": {}}])", R"([{"not": {"entity": "self", "tag": 1}}])", R"([{}])", R"([7])", R"({"entity": "self"})",
           R"([{"all": [{"entity": "activator"}, {"entity": 3}]}])",
           R"([{"query": "test.stacks", "arguments": {"target": {"port": "activator"}}, "require": {"mn": 3}}])",
           R"([{"query": "test.stacks", "arguments": {"target": {"port": "activator"}}, "require": {"min": "3"}}])" })
    {
        SCOPED_TRACE(conditions);
        const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, std::string(R"({"conditions": )") + conditions
            + R"(, "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
        Step({ { volume, actor } });
        EXPECT_TRUE(Calls.empty());
        Calls.clear();
    }

    const EntityId misspelled = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"conditoins": [{"entity": "activator"}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    Step({ { misspelled, actor } });
    EXPECT_TRUE(Calls.empty());
    Calls.clear();

    const EntityId either = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({
        "conditions": [{"any": [{"entity": 3}, {"entity": "activator", "tags": {"any": ["Test.Red"]}}]}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
    Step({ { either, actor } });
    EXPECT_EQ(Calls.size(), 1u) << "the other part settles it";
}

TEST_F(ResponsesFixture, ABindingWithAMemberItDoesNotUnderstandAnswersNothing)
{
    for (const char* policy : { R"("conditions": [{"entity": "activator", "tags": {"any": ["Test.Red"]}}])",
                                R"("enabled": "false")", R"("once": 1)", R"("cooldown": "2")", R"("cooldwn": 2)" })
    {
        SCOPED_TRACE(policy);
        const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, policy);
        Step({ { volume, WorldState.CreateEntity() } });
        EXPECT_TRUE(Calls.empty());
        EXPECT_EQ(ResponseDefinitionsOf(WorldState).Sets.Diagnostics(StateOf(volume).Set).size(), 1u);
        Calls.clear();
    }
}

TEST_F(ResponsesFixture, AMistypedCommandFailsInItsTurnAndStopsUnlessItSaysToContinue)
{
    const auto ran = [&](const std::string& mistyped) {
        Calls.clear();
        const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [)" + mistyped
            + R"(, {"verb": "test.record", "arguments": {"target": {"port": "activator"}}}]})");
        Step({ { volume, WorldState.CreateEntity() } });
        return Calls.size() == 1;
    };
    EXPECT_FALSE(ran(R"({"verb": "test.refuse", "arguments": {"target": {"port": "self"}}, "on_failure": "stpo"})"));
    EXPECT_FALSE(ran(R"({"verb": "test.refuse", "arguments": {"target": {"port": "self"}}, "on_fail": "stop"})"));
    EXPECT_FALSE(ran(R"({"verb": "test.refuse", "argumnets": {}, "on_failure": "continue"})"));
    EXPECT_FALSE(ran(R"({"arguments": {}, "on_failure": "stop"})"));
    EXPECT_FALSE(ran("7"));
    EXPECT_TRUE(ran(R"({"arguments": {}, "on_failure": "continue"})"));
    EXPECT_TRUE(ran(R"({"verb": "test.record", "arguments": {"target": {"prt": "self"}}})"))
        << "it reads as one that continues";
}

TEST_F(ResponsesFixture, AResponsePastALimitSaysSoAndRunsNothing)
{
    const auto listed = [](std::string_view each, std::size_t count) {
        std::string list(each);
        for (std::size_t i = 1; i < count; ++i)
            list.append(", ").append(each);
        return list;
    };
    const auto problemsOf = [&](std::size_t conditions, std::size_t commands) {
        Calls.clear();
        const EntityId volume = PlaceSensor(
            kAuthoredEventName<SensorEntered>,
            R"({"conditions": [)" + listed(R"({"entity": "activator"})", conditions) + R"(], "commands": [)"
                + listed(R"({"verb": "test.record", "arguments": {"target": {"port": "activator"}}})", commands) + "]}");
        Step({ { volume, WorldState.CreateEntity() } });
        const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
        const std::span<const std::string> problems =
            definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(volume).Set).front().Sequence);
        return problems.empty() ? std::string() : problems.front();
    };
    EXPECT_EQ(problemsOf(kMostLogicConditions, 1), "");
    EXPECT_EQ(Calls.size(), 1u);
    EXPECT_NE(problemsOf(kMostLogicConditions + 1, 1).find("8193 conditions, all told; at most 8192"), std::string::npos);
    EXPECT_TRUE(Calls.empty());
    EXPECT_EQ(problemsOf(1, kMostTableSteps), "");
    EXPECT_EQ(Calls.size(), kMostTableSteps);
    EXPECT_NE(problemsOf(1, kMostTableSteps + 1).find("4097 steps, all told; at most 4096"), std::string::npos);
    EXPECT_TRUE(Calls.empty());
}

TEST_F(ResponsesFixture, QueriesNestToTheLimitAndNoFurther)
{
    const auto countedThrough = [](std::uint32_t queries) {
        std::string number = "0";
        for (std::uint32_t i = 0; i < queries; ++i)
            number = R"({"query": "test.one_more", "arguments": {"than": )" + number + "}}";
        return R"({"commands": [{"verb": "test.record", "arguments": {"target": {"port": "activator"}, "amount": )"
            + number + "}}]}";
    };
    const EntityId atLimit = PlaceSensor(kAuthoredEventName<SensorEntered>, countedThrough(kAuthoredQueryDepth));
    const EntityId past = PlaceSensor(kAuthoredEventName<SensorEntered>, countedThrough(kAuthoredQueryDepth + 1));
    const EntityId actor = WorldState.CreateEntity();

    Step({ { atLimit, actor }, { past, actor } });

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_DOUBLE_EQ(Calls[0].Amount, kAuthoredQueryDepth);
    const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const auto problems =
        definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(past).Set).front().Sequence);
    ASSERT_FALSE(problems.empty());
    EXPECT_NE(problems.front().find("at most 8 deep"), std::string::npos) << problems.front();
}

TEST_F(ResponsesFixture, AnAnswerOfTheWrongKindIsRefusedWhenItCompiles)
{
    const EntityId volume = PlaceSensor(kAuthoredEventName<SensorEntered>, R"({"commands": [
        {"verb": "test.record", "arguments": {
            "target": {"port": "activator"},
            "amount": {"query": "test.reach", "member": "clear"}}}]})");
    const EntityId activator = WorldState.CreateEntity();

    Step({ { volume, activator } });

    EXPECT_TRUE(Calls.empty());
    EXPECT_EQ(System->Stats().Failed, 1u);
    const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const auto diagnostics =
        definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(volume).Set).front().Sequence);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_NE(diagnostics[0].find("different kind"), std::string::npos) << diagnostics[0];
}

TEST_F(ResponsesFixture, AZoneThatUnloadsTakesItsWaitingActivationsWithIt)
{
    System->SetCommandBudget(1);
    const StoragePartitionId zone{ 3 };
    Logic.Add(zone);
    const EntityId first = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, {}, zone);
    const EntityId second = PlaceSensor(kAuthoredEventName<SensorEntered>, kRecordActivator, {}, zone);
    const EntityId activator = WorldState.CreateEntity();

    Step({ { first, activator }, { second, activator } });
    ASSERT_EQ(Calls.size(), 1u);
    ASSERT_EQ(System->Pending(), 1u);

    Residency(ZoneResidencyChangeKind::Detaching, zone);
    EXPECT_TRUE(SavedOf(second).Find("bindings")->Find("b")->Find("waiting") != nullptr)
        << "the zone's capture comes after this, and holds what waited";
    WorldState.DestroyEntity(first);
    WorldState.DestroyEntity(second);
    Tick();
    EXPECT_EQ(Calls.size(), 1u) << "an activation ran for a zone that had gone";
    EXPECT_EQ(System->Pending(), 0u);
    EXPECT_EQ(System->Stats().Abandoned, 1u);
}

// ---------------------------------------------------------------------------
// Events announced at an entity: any native producer, through the same machinery.
// ---------------------------------------------------------------------------

TEST_F(ResponsesFixture, AnAnnouncementRunsOnlyTheBindingsOfWhereItHappenedWithTheEventsPorts)
{
    const std::string bindings = Bindings({ Binding("hit", "test.struck", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "self"}, "direction": {"port": "point"}}}]})") });
    const EntityId struck = Place(bindings);
    const EntityId bystander = Place(bindings);
    const EntityId shooter = WorldState.CreateEntity();

    Tick();
    EXPECT_EQ(Announce(struck, TestStruck{ shooter, Charge, Vec3d(1.0f, 2.0f, 3.0f) }), 1u);
    Tick();

    ASSERT_EQ(Calls.size(), 1u) << "an entity answered for what happened at another";
    EXPECT_EQ(Calls[0].Target, struck);
    EXPECT_EQ(Calls[0].Producer, struck) << "the response's provenance is the entity it ran on";
    EXPECT_EQ(Calls[0].Instigator, shooter) << "the event's declared instigator";
    EXPECT_NEAR(Calls[0].Direction.Components[1], 2.0, 1e-5);
    (void)bystander;
}

TEST_F(ResponsesFixture, AnAttributeCrossingIsAnsweredWithWhoeverStruckAsInstigator)
{
    const EntityId struck = Place(Bindings({ Binding("down", "attribute.crossed", kRecordInstigator) }));
    const EntityId shooter = WorldState.CreateEntity();

    Tick();
    EXPECT_EQ(Announce(struck, AttributeCrossed{ .Attribute = "Health", .Threshold = 0.0f, .Before = 20.0f,
                                                        .After = 0.0f, .Direction = ThresholdDirection::Fell, .Instigator = shooter }),
              1u);
    Tick();

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, shooter);
    EXPECT_EQ(Calls[0].Producer, struck);
}

TEST_F(ResponsesFixture, ALinkCrossingIsAnsweredAtBothAperturesWithTheCharacterAsInstigator)
{
    const std::string bindings = Bindings({ Binding("crossed", "link.crossed", kRecordInstigator) });
    ResolvedLink link;
    link.ApertureA = Place(bindings);
    link.ApertureB = Place(bindings);
    const EntityId walker = WorldState.CreateEntity();

    Tick();
    AnnounceLinkCrossed(*Events, link, walker);
    Tick();

    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Target, walker);
    EXPECT_EQ(Calls[1].Target, walker);
    EXPECT_EQ(Calls[0].Producer, link.ApertureA);
    EXPECT_EQ(Calls[1].Producer, link.ApertureB);
}

TEST_F(ResponsesFixture, AJointThatBreaksTellsItsOwnResponsesOnceAndNamesItsEnds)
{
    const std::string bindings = Bindings({ Binding("snapped", "joint.broken", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "b"}}}]})") });
    const EntityId crate = WorldState.CreateEntity();
    const EntityId joint = Place(bindings);
    (void)Place(bindings);
    WorldState.AddComponent<LocalTransform>(joint, {});
    WorldState.AddComponent<WorldTransform>(joint, {});
    WorldState.AddComponent<PhysicsJoint>(joint, PhysicsJoint{ .B = { crate, {} } });

    PhysicsWorld simulation;
    JointBinding joints(simulation);
    JointBreakSystem breaks(joints, *Events);
    const auto step = [&] {
        PhysicsContext context{ Config, Runtime, { 0.1, TickIndex }, WorldState, Logic, nullptr };
        joints.SyncToPhysics(WorldState, Logic, 0);
        breaks.Physics(context);
        WorldState.AdvanceFrame();
        Tick();
    };
    step();
    EXPECT_TRUE(Calls.empty());
    WorldState.TryGet<PhysicsJoint>(joint)->Broken = true;
    step();
    step();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, crate);
    EXPECT_EQ(Calls[0].Producer, joint);
}

// What named stops are for: a switch sends a lift to a floor, and what waits for it hears it arrive.
TEST_F(ResponsesFixture, ASwitchSendsALiftToAFloorAndItsArrivalIsAnswered)
{
    {
        VerbRegistrationScope verbs(*Verbs, "splines");
        AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(WorldState), "splines");
        AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(WorldState), "splines");
        DeclareAuthoredApi<SplineFollowOperations>(&verbs, &queries);
        DeclareAuthoredEvent<SplineArrived>(events);
        ASSERT_TRUE(CommitTogether(verbs, queries, events));
    }
    WorldState.RegisterComponent<Spline>();
    WorldState.RegisterComponent<SplineStops>();
    WorldState.RegisterComponent<SplineFollower>();
    SplineFollowOperations following(WorldState);
    AuthoredApiBindings bound = BindAuthoredApi(Dispatcher.get(), Queries.get(), following);

    const EntityId lift = Place(Bindings({ Binding("called", kAuthoredEventName<SensorEntered>, R"({"commands": [
            {"verb": "spline.go_to_stop", "arguments": {"follower": {"port": "self"}, "stop": {"const": "top"}}}]})"),
                                           Binding("there", "spline.arrived", R"({
            "conditions": [{"query": "spline.is_at_stop", "arguments": {"follower": {"port": "self"}, "stop": {"const": "top"}}, "expect": true}],
            "commands": [{"verb": "test.record", "arguments": {"target": {"port": "spline"}}}]})") }));
    const EntityId shaft = WorldState.CreateEntity();
    for (const EntityId entity : { lift, shaft })
    {
        WorldState.AddComponent<LocalTransform>(entity, {});
        WorldState.AddComponent<WorldTransform>(entity, {});
    }
    SetSpline(WorldState, shaft, std::vector<SplineKnot>{ {}, { .Position = Vec3d(0, 8, 0) } }, false);
    SetSplineStops(WorldState, shaft, std::vector<SplineStop>{ { .Key = "bottom" }, { .Key = "top", .Position = Vec3d(0, 6, 0) } });
    WorldState.AddComponent<SplineFollower>(lift, SplineFollower{ .Spline = { shaft, {} }, .Moving = false });

    SplineFollowSystem follows(Events.get());
    const auto run = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick)
        {
            FixedLogicContext fixed{ .Config = Config, .Runtime = Runtime, .Time = { .DeltaSeconds = 0.1, .TickIndex = TickIndex },
                                     .Entities = WorldState, .Partitions = Logic };
            follows.FixedLogic(fixed);
            Tick();
        }
    };
    run(20);
    EXPECT_EQ(WorldState.TryGet<SplineFollower>(lift)->Distance, 0.0) << "nobody called it";
    Sample({ { lift, WorldState.CreateEntity() } });
    Tick();
    run(20);
    EXPECT_TRUE(Calls.empty()) << "still on its way";
    run(60);
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, shaft);
    EXPECT_NEAR(WorldState.TryGet<LocalTransform>(lift)->Value.Position.Y, 6.0f, 1e-3f);
    bound.Reset();
}

TEST_F(ResponsesFixture, AJointTheStepBreaksTellsItsResponsesOnce)
{
    const std::string bindings = Bindings({ Binding("snapped", "joint.broken", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "b"}}}]})") });
    PhysicsWorld simulation;
    BodyDesc body;
    body.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    body.Position = Vec3d(0.0f, 4.0f, 0.0f);
    body.Motion = BodyMotion::Dynamic;
    body.Layer = CollisionLayer::Moving;
    const EntityId crate = WorldState.CreateEntity();
    WorldState.AddComponent<PhysicsBodyLink>(crate, PhysicsBodyLink{ simulation.AddBody(body) });
    const auto at = [](float x, float y) { return Transform3f(Vec3d(x, y, 0.0f), Quatf::Identity(), Vec3d::One()); };
    WorldState.AddComponent<LocalTransform>(crate, LocalTransform{ at(0.0f, 4.0f) });
    WorldState.AddComponent<WorldTransform>(crate, WorldTransform{ at(0.0f, 4.0f) });
    const EntityId joint = Place(bindings);
    WorldState.AddComponent<LocalTransform>(joint, LocalTransform{ at(0.0f, 5.0f) });
    WorldState.AddComponent<WorldTransform>(joint, WorldTransform{ at(0.0f, 5.0f) });
    WorldState.AddComponent<PhysicsJoint>(
        joint, PhysicsJoint{ .Kind = JointKind::Fixed, .B = { crate, {} }, .BreakForce = 1.0f });

    JointBinding joints(simulation);
    JointBreakSystem breaks(joints, *Events);
    for (int tick = 0; tick < 10; ++tick)
    {
        PhysicsContext context{ Config, Runtime, { 0.1, TickIndex }, WorldState, Logic, nullptr };
        joints.SyncToPhysics(WorldState, Logic, 0);
        simulation.Step(1.0f / 60.0f);
        joints.SyncFromPhysics(WorldState);
        breaks.Physics(context);
        WorldState.AdvanceFrame();
        Tick();
    }
    EXPECT_TRUE(WorldState.TryGet<PhysicsJoint>(joint)->Broken) << "the step broke it, not a hand";
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, crate);
    EXPECT_EQ(Calls[0].Producer, joint);
}

TEST_F(ResponsesFixture, AJointAPortalPartsTellsItsResponsesOnce)
{
    const std::string bindings = Bindings({ Binding("snapped", "joint.broken", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "b"}}}]})") });
    RegisterPhysicsRelocation(WorldState);
    const EntityId crate = WorldState.CreateEntity();
    const EntityId joint = Place(bindings);
    WorldState.AddComponent<LocalTransform>(joint, {});
    WorldState.AddComponent<WorldTransform>(joint, {});
    WorldState.AddComponent<LocalTransform>(crate, {});
    WorldState.AddComponent<WorldTransform>(crate, {});
    WorldState.AddComponent<PhysicsJoint>(joint, PhysicsJoint{ .B = { crate, {} } });

    PhysicsWorld simulation;
    JointBinding joints(simulation);
    JointBreakSystem breaks(joints, *Events);
    const auto step = [&] {
        PhysicsContext context{ Config, Runtime, { 0.1, TickIndex }, WorldState, Logic, nullptr };
        joints.SyncToPhysics(WorldState, Logic, 0);
        breaks.Physics(context);
        WorldState.AdvanceFrame();
        Tick();
    };
    step();
    ASSERT_TRUE(Calls.empty());

    const RigidRelocation through{ .Mapping = Transform3f(Vec3d(20.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One()) };
    ASSERT_EQ(RelocateEntity(WorldState, crate, through).Outcome, RelocationOutcome::Relocated);
    ASSERT_TRUE(WorldState.TryGet<PhysicsJoint>(joint)->Broken);
    step();
    step();
    step();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, crate);
    EXPECT_EQ(Calls[0].Producer, joint);
}

// When a producer runs within the tick decides nothing: whichever side of the
// response pass it runs on, its occurrence is answered at the next tick's pass.
TEST_F(ResponsesFixture, AnOccurrenceRunsAtTheNextTicksPassWhicheverSideOfThePassItsProducerRuns)
{
    const EntityId struck = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }));
    const EntityId shooter = WorldState.CreateEntity();

    // Before the pass, in tick N.
    Advance();
    const std::uint64_t before = TickIndex;
    ASSERT_EQ(Announce(struck, TestStruck{ shooter, Charge, {} }), 1u);
    RunPass();
    EXPECT_TRUE(Calls.empty()) << "an occurrence ran in the pass of the tick it was announced in";
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Tick, before + 1);

    // After the pass, in tick N.
    Calls.clear();
    const std::uint64_t after = TickIndex;
    ASSERT_EQ(Announce(struck, TestStruck{ shooter, Charge, {} }), 1u);
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Tick, after + 1);
}

TEST_F(ResponsesFixture, OccurrencesThatWaitKeepTheirOwnPayloadsWhereSeveralBindingsAnswerOne)
{
    const EntityId first = WorldState.CreateEntity();
    const EntityId second = WorldState.CreateEntity();
    const EntityId twice = Place(Bindings({ Binding("a", "test.struck", kRecordInstigator),
                                            Binding("b", "test.struck", kRecordInstigator) }));
    const EntityId once = Place(Bindings({ Binding("a", "test.struck", kRecordInstigator) }));

    // Announced ahead of this tick's pass, so every one of them waits through it.
    Advance();
    ASSERT_EQ(Announce(twice, TestStruck{ first, Charge, {} }), 2u);
    ASSERT_EQ(Announce(once, TestStruck{ second, Charge, {} }), 1u);
    RunPass();
    ASSERT_TRUE(Calls.empty());
    Tick();

    ASSERT_EQ(Calls.size(), 3u);
    EXPECT_EQ(Calls[0].Target, first);
    EXPECT_EQ(Calls[1].Target, first);
    EXPECT_EQ(Calls[2].Target, second);
}

TEST_F(ResponsesFixture, WhatNobodyAnswersIsNeitherEncodedNorQueued)
{
    const EntityId wall = WorldState.CreateEntity();
    const EntityId other = Place(Bindings({ Binding("used", "test.used", kRecordSelf) }));
    const EntityId shooter = WorldState.CreateEntity();

    EXPECT_EQ(Announce(EntityId{}, TestStruck{ shooter, Charge, {} }), 0u);
    EXPECT_EQ(Announce(wall, TestStruck{ shooter, Charge, {} }), 0u);
    EXPECT_EQ(System->Stats().Offered, 0u);

    // Responses, but none to this event.
    EXPECT_EQ(Announce(other, TestStruck{ shooter, Charge, {} }), 0u);
    EXPECT_EQ(System->Stats().Offered, 1u);
    EXPECT_EQ(Events->EncodedCount(), 0u);
    EXPECT_EQ(System->Pending(), 0u);
}

TEST_F(ResponsesFixture, AnEntityAnswersSeveralOccurrencesEachWithItsOwnPolicy)
{
    // One switch: a charge shot opens (once), a use toggles (with a cooldown),
    // and walking into it records the walker -- no child entities.
    const EntityId switchEntity = Place(Bindings({
        Binding("shot", "test.struck", R"({
            "conditions": [{"tag": "attack", "tags": {"any": ["Test.Attack.Charge"]}}],
            "commands": [{"verb": "test.record", "arguments": {"target": {"port": "self"}}}]})", R"("once": true)"),
        Binding("use", "test.used", R"({"commands": [{"verb": "test.second", "arguments": {"target": {"port": "user"}}}]})",
                R"("cooldown": 1.0)"),
        Binding("walk", kAuthoredEventName<SensorEntered>, kRecordActivator),
    }));
    const EntityId player = WorldState.CreateEntity();

    ASSERT_EQ(Announce(switchEntity, TestStruck{ player, Default, {} }), 1u);
    ASSERT_EQ(Announce(switchEntity, TestUsed{ player }), 1u);
    Step({ { switchEntity, player } });
    ASSERT_EQ(Calls.size(), 2u) << "the default shot failed its condition; use and walk ran";
    EXPECT_EQ(Calls[0].Verb, "test.second");
    EXPECT_EQ(Calls[1].Target, player);

    ASSERT_EQ(Announce(switchEntity, TestStruck{ player, Charge, {} }), 1u);
    ASSERT_EQ(Announce(switchEntity, TestUsed{ player }), 0u) << "use admitted while cooling";
    Tick();
    ASSERT_EQ(Calls.size(), 3u);
    EXPECT_EQ(Calls[2].Target, switchEntity);

    // The shot binding is spent; the others are not.
    const std::span<const ResponseBindingDesc> set =
        ResponseDefinitionsOf(WorldState).Sets.Bindings(StateOf(switchEntity).Set);
    const int shot = FindResponseBinding(set, ResponseKeyHash("shot"));
    ASSERT_GE(shot, 0);
    EXPECT_EQ(StateOf(switchEntity).Consumed, 1u << shot);
    EXPECT_EQ(Announce(switchEntity, TestStruck{ player, Charge, {} }), 0u);
}

TEST_F(ResponsesFixture, TwoOccurrencesBeforeThePassRunAOnceBindingOnce)
{
    const EntityId switchEntity =
        Place(Bindings({ Binding("shot", "test.struck", kRecordSelf, R"("once": true)") }));
    const EntityId a = WorldState.CreateEntity();
    const EntityId b = WorldState.CreateEntity();

    ASSERT_EQ(Announce(switchEntity, TestStruck{ a, Charge, {} }), 1u);
    ASSERT_EQ(Announce(switchEntity, TestStruck{ b, Charge, {} }), 1u);
    Tick();

    EXPECT_EQ(Calls.size(), 1u) << "two projectiles in one tick ran a once binding twice";
    EXPECT_EQ(System->Pending(), 0u);
    EXPECT_EQ(StateOf(switchEntity).Consumed, 1u);
}

// A once binding is spent by the first occurrence whose conditions hold, not
// by the first admitted: a default shot and a charge shot in one tick still
// open a charge-only switch.
TEST_F(ResponsesFixture, AFailingConditionLeavesAOnceBindingForTheNextOccurrence)
{
    const EntityId switchEntity = Place(Bindings({ Binding("shot", "test.struck", R"({
        "conditions": [{"tag": "attack", "tags": {"any": ["Test.Attack.Charge"]}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "instigator"}}}]})",
                                                            R"("once": true)") }));
    const EntityId weak = WorldState.CreateEntity();
    const EntityId strong = WorldState.CreateEntity();

    ASSERT_EQ(Announce(switchEntity, TestStruck{ weak, Default, {} }), 1u);
    ASSERT_EQ(Announce(switchEntity, TestStruck{ strong, Strong, {} }), 1u);
    ASSERT_EQ(Announce(switchEntity, TestStruck{ strong, Charge, {} }), 1u);
    Tick();

    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, strong) << "a charged-strong shot is a charge shot, hierarchically";
}

TEST_F(ResponsesFixture, AnOccurrenceWaitingOutACooldownIsHeldBackWhenItRuns)
{
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf, R"("cooldown": 0.5)") }));
    const EntityId shooter = WorldState.CreateEntity();

    ASSERT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    ASSERT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    Tick();
    EXPECT_EQ(Calls.size(), 1u) << "the second admitted occurrence ran inside the first's cooldown";
    EXPECT_EQ(System->Pending(), 0u);

    ASSERT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 0u) << "admitted while cooling";
    for (int i = 0; i < 5; ++i)
        Tick();
    ASSERT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    Tick();
    EXPECT_EQ(Calls.size(), 2u);
}

TEST_F(ResponsesFixture, ATagConditionNeedsATagPortAndKnownTags)
{
    const EntityId target = Place(Bindings({
        Binding("wrong_port", "test.struck", R"({"conditions": [{"tag": "instigator", "tags": {"any": ["Test.Red"]}}]})"),
        Binding("no_tag", "test.struck", R"({"conditions": [{"tag": "attack", "tags": {"any": ["Test.Nothing"]}}]})"),
    }));
    ASSERT_EQ(Announce(target, TestStruck{ target, Charge, {} }), 2u);
    Tick();

    EXPECT_EQ(System->Stats().Gated, 2u) << "a condition that did not compile held";
    const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const std::span<const ResponseBindingDesc> set = definitions.Sets.Bindings(StateOf(target).Set);
    ASSERT_EQ(set.size(), 2u);
    const auto noTag = definitions.Sequences.Diagnostics(set[0].Sequence);
    const auto wrongPort = definitions.Sequences.Diagnostics(set[1].Sequence);
    ASSERT_EQ(noTag.size(), 1u);
    EXPECT_NE(noTag[0].find("Test.Nothing"), std::string::npos) << noTag[0];
    ASSERT_EQ(wrongPort.size(), 1u);
    EXPECT_NE(wrongPort[0].find("not a gameplay tag"), std::string::npos) << wrongPort[0];
}

// ---------------------------------------------------------------------------
// Lifetimes: what is captured, what is abandoned.
// ---------------------------------------------------------------------------

TEST_F(ResponsesFixture, ADestroyedRecipientStillRunsWhatItCaptured)
{
    const EntityId barrel = Place(Bindings({ Binding("detonated", "test.struck", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "instigator"}}},
        {"verb": "test.second", "arguments": {"target": {"port": "self"}}}]})",
                                                      R"("once": true)") }));
    const EntityId wall = WorldState.CreateEntity();

    // The producer delivers, then ends the entity in the same tick.
    ASSERT_EQ(Announce(barrel, TestStruck{ wall, Charge, {} }), 1u);
    ASSERT_EQ(Announce(barrel, TestStruck{ wall, Charge, {} }), 1u);
    WorldState.DestroyEntity(barrel);
    Tick();

    ASSERT_EQ(Calls.size(), 2u) << "a terminal response did not run, or ran twice";
    EXPECT_EQ(Calls[0].Target, wall) << "a command naming another entity still acts on it";
    EXPECT_EQ(Calls[1].Target, barrel) << "self is the captured, now stale, id";
    EXPECT_FALSE(WorldState.IsAlive(Calls[1].Target));
    EXPECT_EQ(System->Pending(), 0u);
}

TEST_F(ResponsesFixture, AResponseInADetachedZoneIsAbandonedNotRunAsTerminal)
{
    const StoragePartitionId zone{ 4 };
    Logic.Add(zone);
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }), zone);
    const EntityId shooter = WorldState.CreateEntity();

    ASSERT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    Residency(ZoneResidencyChangeKind::Detaching, zone);
    WorldState.DestroyEntity(target);
    Logic.Remove(zone);
    Tick();

    EXPECT_TRUE(Calls.empty()) << "a zone that streamed out ran its entity's responses";
}

TEST_F(ResponsesFixture, AReactionThatAnnouncesRunsItsChainOneLinkPerPass)
{
    // The first's response records itself, then strikes whoever struck it.
    const EntityId first = Place(Bindings({ Binding("hit", "test.struck", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "self"}}},
        {"verb": "test.strike", "arguments": {"target": {"port": "instigator"}}}]})") }));
    const EntityId second = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }));

    ASSERT_EQ(Announce(first, TestStruck{ second, Charge, {} }), 1u);
    Tick();
    ASSERT_EQ(Calls.size(), 1u) << "a reaction's reaction ran inside it";
    EXPECT_EQ(Calls[0].Target, first);
    EXPECT_EQ(System->Pending(), 1u);
    Tick();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[1].Target, second);
}

TEST_F(ResponsesFixture, AFullQueueRefusesAndCountsAndKeepsWhatItAdmitted)
{
    System->SetCapacity(2);
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }));
    const EntityId shooter = WorldState.CreateEntity();

    EXPECT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    EXPECT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    const AuthoredEventReceipt full = Events->Announce(target, TestStruck{ shooter, Charge, {} });
    EXPECT_EQ(full.Admitted, 0u);
    EXPECT_EQ(full.NoRoom, 1u);
    EXPECT_EQ(System->Stats().Refused, 1u);
    Tick();
    EXPECT_EQ(Calls.size(), 2u);
}

TEST_F(ResponsesFixture, WhatWaitedForItsZoneTakesNoRoomInTheQueueFromOthers)
{
    System->SetCapacity(2);
    const StoragePartitionId zone{ 7 };
    Logic.Add(zone);
    const EntityId asleep = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }), zone);
    const EntityId awake = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }));
    ASSERT_EQ(Announce(asleep, TestStruck{ {}, Charge, {} }), 1u);
    ASSERT_EQ(Announce(asleep, TestStruck{ {}, Charge, {} }), 1u);
    Logic.Remove(zone);
    Tick();
    ASSERT_TRUE(Calls.empty());

    System->SetCommandBudget(1);
    Logic.Add(zone);
    Tick();
    ASSERT_EQ(Calls.size(), 1u) << "one of the two still waits, for the next pass";
    EXPECT_EQ(Announce(awake, TestStruck{ {}, Charge, {} }), 1u);
    EXPECT_EQ(Announce(awake, TestStruck{ {}, Charge, {} }), 1u);
    EXPECT_EQ(Announce(awake, TestStruck{ {}, Charge, {} }), 0u) << "two of its own fill it";
    EXPECT_EQ(System->Stats().Refused, 1u);
}

TEST_F(ResponsesFixture, APayloadItsDeclarationRefusesIsNotAdmitted)
{
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf) }));
    EXPECT_EQ(Events->Announce(target, TestMisstruck{ target }).Outcome, AuthoredAnnounceOutcome::Refused);
    EXPECT_EQ(System->Pending(), 0u);
}

// ---------------------------------------------------------------------------
// Listening elsewhere: a binding's "from".
// ---------------------------------------------------------------------------

namespace
{
constexpr std::string_view kRecordSource = R"({"commands": [
    {"verb": "test.record", "arguments": {"target": {"port": "source"}}}]})";
constexpr std::string_view kFromAnywhere = R"("from": "anywhere")";

std::string FromEntity(PersistentEntityId identity)
{
    return "\"from\": {\"entity\": \"" + PersistentEntityIdToString(identity) + "\"}";
}
}

TEST_F(ResponsesFixture, ABindingFromAnywhereAnswersWhatHappensAtAnyEntityAndIsToldWhich)
{
    const EntityId alarm = Place(Bindings({ Binding("any", "test.struck", kRecordSource, kFromAnywhere) }));
    const EntityId wall = WorldState.CreateEntity();
    const EntityId shooter = WorldState.CreateEntity();

    EXPECT_EQ(Announce(wall, TestStruck{ shooter, Charge, {} }), 1u);
    EXPECT_EQ(Announce(alarm, TestStruck{ shooter, Charge, {} }), 1u) << "once, at itself as anywhere else";
    EXPECT_EQ(Announce(EntityId{}, TestStruck{ shooter, Charge, {} }), 1u) << "what happens at no entity is anywhere";
    EXPECT_EQ(Announce(wall, TestUsed{ shooter }), 0u);
    Tick();

    ASSERT_EQ(Calls.size(), 3u);
    EXPECT_EQ(Calls[0].Target, wall);
    EXPECT_EQ(Calls[0].Producer, alarm);
    EXPECT_EQ(Calls[0].Instigator, shooter);
    EXPECT_EQ(Calls[1].Target, alarm);
    EXPECT_FALSE(Calls[2].Target.IsValid());
}

TEST_F(ResponsesFixture, ABindingFromAnEntityAnswersOnlyWhatHappensAtIt)
{
    const PersistentEntityId leverName{ 0x51 };
    const EntityId door =
        Place(Bindings({ Binding("open", "test.used", kRecordSource, FromEntity(leverName)),
                         Binding("own", "test.used", kSecondSelf) }));
    const EntityId other = PlaceNamed(PersistentEntityId{ 0x52 });
    const EntityId user = WorldState.CreateEntity();

    EXPECT_EQ(Announce(other, TestUsed{ user }), 0u);
    // Named before it exists, as one in a zone still to load is.
    const EntityId lever = PlaceNamed(leverName);
    EXPECT_EQ(Announce(lever, TestUsed{ user }), 1u);
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, lever);
    EXPECT_EQ(Calls[0].Producer, door);

    EXPECT_EQ(Announce(door, TestUsed{ user }), 1u);
    Tick();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[1].Verb, "test.second") << "at itself, only its own binding answers";
}

namespace
{
EntitySlot Slot(std::string key, std::vector<PersistableRef> entities)
{
    return { .Key = std::move(key), .Entities = std::move(entities) };
}
constexpr std::string_view kFromLevers = R"("from": {"slot": "levers"})";
constexpr std::string_view kRecordGate = R"({"commands": [
    {"verb": "test.record", "arguments": {"target": {"slot": "gate"}}}]})";
} // namespace

TEST_F(ResponsesFixture, ABindingFromASlotAnswersForWhateverIsInItAndNothingElse)
{
    const PersistentEntityId awayName{ 0x53 };
    const EntityId here = WorldState.CreateEntity();
    const EntityId other = WorldState.CreateEntity();
    const EntityId user = WorldState.CreateEntity();
    const EntityId door = Place(Bindings({ Binding("open", "test.used", kRecordSource, kFromLevers) }));
    SetEntitySlots(WorldState, door, std::array{ Slot("levers", { { .Entity = here, .Target = {} },
                                                                 { .Entity = {}, .Target = awayName } }),
                                                 Slot("others", { { .Entity = other, .Target = {} } }) });

    EXPECT_EQ(Announce(other, TestUsed{ user }), 0u) << "it is in another of its slots";
    EXPECT_EQ(Announce(here, TestUsed{ user }), 1u);
    EXPECT_EQ(Events->Availability(here, TestUsed{ user }).Readiness, AuthoredEventReadiness::Available);
    EXPECT_EQ(Announce(PlaceNamed(awayName), TestUsed{ user }), 1u) << "it came with its zone";
    Tick();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Target, here);

    SetEntitySlots(WorldState, door, std::array{ Slot("levers", { { .Entity = other, .Target = {} } }) });
    EXPECT_EQ(Announce(here, TestUsed{ user }), 0u);
    EXPECT_EQ(Announce(other, TestUsed{ user }), 1u);
    WorldState.DestroyEntity(door);
    EXPECT_EQ(Announce(other, TestUsed{ user }), 0u);
}

TEST_F(ResponsesFixture, ACommandActsOnTheEntityInASlotEvenOnceItsOwnEntityHasEnded)
{
    const EntityId gate = WorldState.CreateEntity();
    const EntityId barrel = Place(Bindings({ Binding("open", "test.struck", kRecordGate) }));
    SetEntitySlots(WorldState, barrel, std::array{ Slot("gate", { { .Entity = gate, .Target = {} } }) });

    ASSERT_EQ(Announce(barrel, TestStruck{ gate, Charge, {} }), 1u);
    WorldState.DestroyEntity(barrel);
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, gate);
    EXPECT_EQ(EntitySlotStoreOf(WorldState).Lists().Stats().Live, 0u) << "nothing reads its slots any more";
}

TEST_F(ResponsesFixture, ASlotWithNoOneEntityToGiveFailsTheCommandAndSaysWhichArgument)
{
    const EntityId gate = WorldState.CreateEntity();
    const EntityId other = WorldState.CreateEntity();
    const EntityId ended = WorldState.CreateEntity();
    WorldState.DestroyEntity(ended);
    const std::pair<std::vector<EntitySlot>, const char*> slots[] = {
        { {}, "it has no slots" },
        { { Slot("gate", {}) }, "nothing is in it" },
        { { Slot("gate", { { .Entity = ended, .Target = {} } }) }, "it ended" },
        { { Slot("gate", { { .Entity = gate, .Target = {} }, { .Entity = other, .Target = {} } }) }, "there are two" },
    };
    for (const auto& [given, why] : slots)
    {
        const EntityId lever = Place(Bindings({ Binding("open", "test.used", kRecordGate) }));
        SetEntitySlots(WorldState, lever, given);
        const std::uint64_t failed = System->Stats().Failed;
        ASSERT_EQ(Announce(lever, TestUsed{ gate }), 1u) << why;
        Tick();
        EXPECT_EQ(System->Stats().Failed, failed + 1) << why;
    }
    EXPECT_TRUE(Calls.empty());
}

TEST_F(ResponsesFixture, SeveralListenersAnswerInEntityOrderWhateverOrderTheyBeganIn)
{
    const std::string listening = Bindings({ Binding("any", "test.used", kRecordSelf, kFromAnywhere) });
    const std::string quiet = Bindings({ Binding("own", "test.used", kRecordSelf) });
    const EntityId first = Place(quiet);
    const EntityId second = Place(listening);
    const EntityId third = Place(listening);
    ASSERT_TRUE(SetResponseBindings(WorldState, first, Json(listening)));

    EXPECT_EQ(Announce(third, TestUsed{ first }), 3u);
    Tick();
    ASSERT_EQ(Calls.size(), 3u);
    EXPECT_EQ(Calls[0].Target, first);
    EXPECT_EQ(Calls[1].Target, second);
    EXPECT_EQ(Calls[2].Target, third);
}

TEST_F(ResponsesFixture, OneHappeningWithTwoEndsIsAnsweredOnceByWhoListensAnywhere)
{
    const EntityId alarm = Place(Bindings({ Binding("any", "link.crossed", kRecordSource, kFromAnywhere) }));
    const PersistentEntityId farName{ 0x61 };
    const EntityId lamp = Place(Bindings({ Binding("far", "link.crossed", kRecordSource, FromEntity(farName)) }));
    ResolvedLink link;
    link.ApertureA = WorldState.CreateEntity();
    link.ApertureB = PlaceNamed(farName);

    AnnounceLinkCrossed(*Events, link, WorldState.CreateEntity());
    Tick();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Producer, alarm);
    EXPECT_EQ(Calls[0].Target, link.ApertureA);
    EXPECT_EQ(Calls[1].Producer, lamp);
    EXPECT_EQ(Calls[1].Target, link.ApertureB);
}

TEST_F(ResponsesFixture, AnEntityStopsListeningWhenItEndsOrItsBindingsNoLongerSaySo)
{
    const std::string listening = Bindings({ Binding("any", "test.used", kRecordSelf, kFromAnywhere) });
    const EntityId ends = Place(listening);
    const EntityId changes = Place(listening);
    const EntityId loses = Place(listening);
    const EntityId user = WorldState.CreateEntity();
    EXPECT_EQ(Announce(user, TestUsed{ user }), 3u);

    WorldState.DestroyEntity(ends);
    EXPECT_EQ(Announce(user, TestUsed{ user }), 2u);
    ASSERT_TRUE(SetResponseBindings(WorldState, changes, Json(Bindings({ Binding("own", "test.used", kRecordSelf) }))));
    EXPECT_EQ(Announce(user, TestUsed{ user }), 1u);
    WorldState.RemoveComponent<Responses>(loses);
    EXPECT_EQ(Announce(user, TestUsed{ user }), 0u);
    ASSERT_TRUE(SetResponseBindings(WorldState, changes, Json(listening)));
    EXPECT_EQ(Announce(user, TestUsed{ user }), 1u);
}

TEST_F(ResponsesFixture, AListenerInAZoneThatRunsNoLogicHearsNothingUntilItDoes)
{
    const StoragePartitionId zone{ 5 };
    (void)Place(Bindings({ Binding("any", "test.used", kRecordSelf, kFromAnywhere) }), zone);
    const EntityId user = WorldState.CreateEntity();

    StopLogic(zone);
    EXPECT_EQ(Announce(user, TestUsed{ user }), 0u);
    EXPECT_EQ(System->Pending(), 0u);
    StartLogic(zone);
    EXPECT_EQ(Announce(user, TestUsed{ user }), 1u);
}

TEST_F(ResponsesFixture, AFromThatIsNotUnderstoodIsReportedAndItsBindingAnswersNothing)
{
    for (const char* from : { R"("from": "everywhere")", R"("from": {"entity": "the lever"})", R"("from": {})",
                              R"("from": {"slot": "two words"})" })
    {
        const EntityId target = Place(Bindings({ Binding("b", "test.used", kRecordSelf, from) }));
        const std::span<const std::string> diagnostics =
            ResponseDefinitionsOf(WorldState).Sets.Diagnostics(StateOf(target).Set);
        ASSERT_FALSE(diagnostics.empty()) << from;
        EXPECT_NE(diagnostics[0].find("'from' is"), std::string::npos) << diagnostics[0];
        EXPECT_EQ(Announce(target, TestUsed{ target }), 0u) << from;
    }
}

TEST_F(ResponsesFixture, AnEventFieldThatAPortHidesIsReported)
{
    {
        AuthoredEventDefinition fired;
        fired.Name = "test.fired";
        fired.Payload.Children.push_back(MakeDataField(DataFieldKind::Entity, "source", "Source"));
        AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(WorldState), "game");
        (void)events.Declare(std::move(fired));
        ASSERT_TRUE(events.Commit());
    }
    const EntityId target = Place(Bindings({ Binding("b", "test.fired", kRecordSource) }));
    ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const VerbSequenceKey sequence = definitions.Sets.Bindings(StateOf(target).Set).front().Sequence;
    (void)definitions.Sequences.Resolve(sequence, WorldState, nullptr, nullptr);
    ASSERT_EQ(definitions.Sequences.Diagnostics(sequence).size(), 1u);
    EXPECT_NE(definitions.Sequences.Diagnostics(sequence)[0].find("named 'source'"), std::string::npos);
}

TEST_F(ResponsesFixture, AvailabilityCountsWhoListensAtTheEntityByNameAndNotWhoListensAnywhere)
{
    const PersistentEntityId leverName{ 0x71 };
    const EntityId lever = PlaceNamed(leverName);
    const EntityId user = WorldState.CreateEntity();
    (void)Place(Bindings({ Binding("any", "test.used", kRecordSelf, kFromAnywhere) }));
    EXPECT_EQ(Events->Availability(lever, TestUsed{ user }).Readiness, AuthoredEventReadiness::Unanswered);

    const EntityId door = Place(Bindings({ Binding("open", "test.used", kRecordSelf, FromEntity(leverName)) }));
    EXPECT_EQ(Events->Availability(lever, TestUsed{ user }).Readiness, AuthoredEventReadiness::Available);
    ASSERT_EQ(SetEnabled(door, "open", false), VerbAdmission::Accepted);
    EXPECT_EQ(Events->Availability(lever, TestUsed{ user }).Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_EQ(System->Pending(), 0u);
    EXPECT_EQ(Events->OccurrencesHeld(), 0u);
}

TEST_F(ResponsesFixture, AMachineThatIsNotTheAuthorityIsUnsureOnlyOfWhatSomethingListensFor)
{
    const EntityId bare = WorldState.CreateEntity();
    const EntityId door = Place(Bindings({ Binding("open", "test.used", kRecordSelf) }));
    ASSERT_EQ(SetEnabled(door, "open", false), VerbAdmission::Accepted);
    WorldState.SetResource(SimulationAuthority{ .Authoritative = false });
    EXPECT_TRUE(Events->Availability(bare, TestUsed{ door }).RuntimeStateKnown) << "nothing would answer it anywhere";
    const AuthoredEventAvailability answer = Events->Availability(door, TestUsed{ door });
    EXPECT_FALSE(answer.RuntimeStateKnown);
    EXPECT_EQ(answer.Readiness, AuthoredEventReadiness::Available) << "it is not told what is switched off";
}

TEST_F(ResponsesFixture, AvailabilityDoesNotCountAListenerWhoseZoneRunsNoLogic)
{
    const PersistentEntityId leverName{ 0x71 };
    const EntityId lever = PlaceNamed(leverName);
    const StoragePartitionId zone{ 5 };
    (void)Place(Bindings({ Binding("open", "test.used", kRecordSelf, FromEntity(leverName)) }), zone);

    StopLogic(zone);
    EXPECT_EQ(Events->Availability(lever, TestUsed{ lever }).Readiness, AuthoredEventReadiness::Unanswered);
    EXPECT_EQ(Announce(lever, TestUsed{ lever }), 0u);
    StartLogic(zone);
    EXPECT_EQ(Events->Availability(lever, TestUsed{ lever }).Readiness, AuthoredEventReadiness::Available);
}

// As a saved record is, over the entity content made.
TEST_F(ResponsesFixture, AListenerLoadedOverHearsOnlyAsItNowSaysAndNothingOnceItIsGone)
{
    const PersistentEntityId leverName{ 0x71 };
    const PersistentEntityId wheelName{ 0x72 };
    const EntityId lever = PlaceNamed(leverName);
    const EntityId wheel = PlaceNamed(wheelName);
    const std::string byLever = Bindings({ Binding("open", "test.used", kRecordSelf, FromEntity(leverName)) });
    const std::string byWheel = Bindings({ Binding("open", "test.used", kRecordSelf, FromEntity(wheelName)) });
    const EntityId door = Place(byLever);
    const std::unique_ptr<IComponentSerializer> serializer = MakeResponsesSerializer();
    SceneSerializationContext context(Logging);
    const auto loadOver = [&](const std::string& bindings) {
        const JsonValue record = Json(R"({"bindings": )" + bindings + "}");
        JsonReadArchive archive(record);
        ASSERT_TRUE(serializer->LoadIntoWorld(archive, door, WorldState, context));
    };

    loadOver(byLever);
    EXPECT_EQ(Announce(lever, TestUsed{ lever }), 1u);
    loadOver(byWheel);
    EXPECT_EQ(Announce(lever, TestUsed{ lever }), 0u);
    EXPECT_EQ(Announce(wheel, TestUsed{ lever }), 1u);

    WorldState.DestroyEntity(door);
    EXPECT_EQ(Announce(lever, TestUsed{ lever }), 0u);
    EXPECT_EQ(Announce(wheel, TestUsed{ lever }), 0u);
}

// The level this is for: a door elsewhere that opens once enough are counted.
TEST_F(ResponsesFixture, ACounterElsewhereReachingAValueIsAnsweredOnce)
{
    const EntityId door = Place(Bindings({ Binding("open", "counter.changed", R"({
        "conditions": [{"value": {"port": "value"}, "at_least": {"const": 3}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "self"}}}]})",
                                                   R"("from": "anywhere", "once": true)") }));
    const GameplayTagId coins = *Tags->RegisterTag("Test.Coins");
    const EntityId holder = WorldState.CreateEntity();
    for (const std::int32_t value : { 1, 2, 3, 4 })
    {
        (void)Announce(holder, CounterChanged{ .Name = coins, .Value = value, .Holder = holder });
        Tick();
        EXPECT_EQ(Calls.size(), value < 3 ? 0u : 1u) << value;
    }
    EXPECT_EQ(Calls[0].Producer, door);
}

// ---------------------------------------------------------------------------
// Binding identity, schemas and zone memory.
// ---------------------------------------------------------------------------

TEST_F(ResponsesFixture, ASetChangeKeepsStateByKeyAndResetsAChangedBinding)
{
    const std::string kept = Binding("kept", "test.struck", kRecordSelf, R"("once": true)");
    const EntityId target = Place(Bindings({ Binding("changed", "test.used", kRecordSelf), kept }));
    ASSERT_EQ(Announce(target, TestStruck{ target, Charge, {} }), 1u);
    Tick();
    ASSERT_EQ(SetEnabled(target, "changed", false), VerbAdmission::Accepted);

    // A binding added ahead of both by key moves every position.
    ASSERT_TRUE(SetResponseBindings(WorldState, target,
                                    Json(Bindings({ Binding("added", "test.used", kRecordSelf),
                                                    Binding("changed", "test.used", kRecordInstigator), kept }))));
    const std::span<const ResponseBindingDesc> set =
        ResponseDefinitionsOf(WorldState).Sets.Bindings(StateOf(target).Set);
    const int keptAt = FindResponseBinding(set, ResponseKeyHash("kept"));
    const int changedAt = FindResponseBinding(set, ResponseKeyHash("changed"));
    ASSERT_EQ(keptAt, 2);
    EXPECT_EQ(StateOf(target).Consumed, 1u << keptAt) << "the consumed state did not follow its key";
    EXPECT_EQ(StateOf(target).Disabled & (1u << changedAt), 0u)
        << "a binding whose text changed kept the state of the old text";
}

TEST_F(ResponsesFixture, AChangedEventDeclarationAbandonsWhatWasCapturedAndRecompiles)
{
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "self"}, "amount": {"port": "distance"}}}]})") }));
    ASSERT_EQ(Announce(target, TestStruck{ target, Charge, {} }), 1u);
    Tick();
    EXPECT_EQ(System->Stats().Failed, 1u) << "a port the event did not declare read as something";

    ASSERT_EQ(Announce(target, TestStruck{ target, Charge, {} }), 1u);
    {
        AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(WorldState), "test");
        (void)events.Declare(StruckEvent(true));
        ASSERT_TRUE(events.Commit());
    }
    Tick();
    EXPECT_EQ(System->Stats().Abandoned, 1u) << "a payload captured under the old declaration ran";

    // What next reads the binding compiles it against the new payload.
    ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    const VerbSequenceKey sequence = definitions.Sets.Bindings(StateOf(target).Set).front().Sequence;
    definitions.Sequences.Revalidate(WorldState);
    ASSERT_NE(definitions.Sequences.Resolve(sequence, WorldState, nullptr, nullptr), nullptr);
    EXPECT_TRUE(definitions.Sequences.Diagnostics(sequence).empty())
        << "the binding did not recompile against the new declaration";
}

TEST_F(ResponsesFixture, AnUndeclaredEventIsReportedAndItsBindingNeverMatches)
{
    const EntityId target = Place(Bindings({ Binding("hit", "test.nothing", kRecordSelf) }));
    ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
    (void)definitions.Sets.Resolve(StateOf(target).Set, WorldState);
    const std::span<const std::string> diagnostics = definitions.Sets.Diagnostics(StateOf(target).Set);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_NE(diagnostics[0].find("test.nothing"), std::string::npos);
    EXPECT_EQ(Announce(target, TestStruck{ target, Charge, {} }), 0u);
}

TEST_F(ResponsesFixture, ASavedFormWritesConsumedAndDisabledBindingsAndReadsThemBack)
{
    const std::string bindings = Bindings({ Binding("open", "test.struck", kRecordSelf, R"("once": true)"),
                                            Binding("use", "test.used", kRecordSelf),
                                            Binding("idle", "test.used", kRecordInstigator) });
    const EntityId placed = Place(bindings);
    ASSERT_EQ(Announce(placed, TestStruck{ placed, Charge, {} }), 1u);
    Tick();
    ASSERT_EQ(SetEnabled(placed, "use", false), VerbAdmission::Accepted);
    const Responses before = StateOf(placed);
    ASSERT_NE(before.Consumed, 0u);

    const std::unique_ptr<IComponentSerializer> serializer = MakeResponsesSerializer();
    SceneSerializationContext context(Logging);
    context.Purpose = SceneRecordPurpose::Save;
    JsonWriteArchive written;
    ASSERT_TRUE(serializer->Save(written, placed, WorldState, context));
    const JsonValue saved = written.TakeValue();
    const JsonValue* open = saved.Find("bindings")->Find("open");
    const JsonValue* use = saved.Find("bindings")->Find("use");
    ASSERT_NE(open, nullptr);
    ASSERT_NE(use, nullptr);
    EXPECT_EQ(JsonStringify(*open->Find("consumed")), "true");
    EXPECT_EQ(JsonStringify(*use->Find("enabled")), "false");
    EXPECT_EQ(saved.Find("bindings")->Find("idle")->Find("consumed"), nullptr);

    const EntityId reloaded = WorldState.CreateEntity();
    JsonReadArchive read(saved);
    ASSERT_TRUE(serializer->LoadIntoWorld(read, reloaded, WorldState, context));
    EXPECT_EQ(StateOf(reloaded).Consumed, before.Consumed);
    EXPECT_EQ(StateOf(reloaded).Disabled, before.Disabled);
    EXPECT_TRUE(ResponseDefinitionsOf(WorldState).Sets.Diagnostics(StateOf(reloaded).Set).empty())
        << "consumed is state, not an authored member";
}

TEST_F(ResponsesFixture, EqualRowsWriteTheSameSavedFormWhateverIsInternedSince)
{
    const std::string bindings = Bindings({ Binding("open", "test.struck", kRecordSelf, R"("once": true)") });
    const EntityId placed = Place(bindings);
    const std::unique_ptr<IComponentSerializer> serializer = MakeResponsesSerializer();
    EXPECT_TRUE(serializer->SavedFormFromRowAlone(&StateOf(placed)));
    SceneSerializationContext context(Logging);
    context.Purpose = SceneRecordPurpose::Save;
    const auto saved = [&] {
        JsonWriteArchive archive;
        EXPECT_TRUE(serializer->Save(archive, placed, WorldState, context));
        return JsonStringify(archive.TakeValue());
    };
    WorldState.TryGet<Responses>(placed)->Consumed = 1u;
    const std::string before = saved();
    (void)Place(Bindings({ Binding("use", "test.struck", kRecordSelf, R"("once": true)") }));
    EXPECT_EQ(saved(), before);
}

TEST_F(ResponsesFixture, ACooldownIsSavedAsTheTicksThatAreLeftAndGoesOn)
{
    const EntityId target = Place(Bindings({ Binding("hit", "test.struck", kRecordSelf, R"("cooldown": 0.5)") }));
    const EntityId shooter = WorldState.CreateEntity();
    ASSERT_EQ(Announce(target, TestStruck{ shooter, Charge, {} }), 1u);
    Tick();
    Tick();
    const JsonValue saved = SavedOf(target);
    EXPECT_EQ(JsonStringify(*saved.Find("bindings")->Find("hit")->Find("cooling")), R"([{"remaining_ticks":4}])");
    const std::unique_ptr<IComponentSerializer> serializer = MakeResponsesSerializer();
    EXPECT_FALSE(serializer->SavedFormFromRowAlone(&StateOf(target))) << "a capture would keep a cooldown that ran down";

    const EntityId loaded = LoadedFrom(saved);
    EXPECT_EQ(JsonStringify(SavedOf(loaded)), JsonStringify(saved)) << "saved again before anything ran";
    for (int i = 0; i < 6; ++i)
    {
        Tick();
        EXPECT_EQ(Announce(loaded, TestStruck{ shooter, Charge, {} }), Announce(target, TestStruck{ shooter, Charge, {} }))
            << "after " << i;
    }
    for (int i = 0; i < 8; ++i)
        Tick();
    EXPECT_TRUE(serializer->SavedFormFromRowAlone(&StateOf(target)));
    EXPECT_TRUE(serializer->SavedFormFromRowAlone(&StateOf(loaded)));
    EXPECT_EQ(JsonStringify(SavedOf(loaded)).find("cooling"), std::string::npos);
}

TEST_F(ResponsesFixture, ACooldownOfOneInstigatorIsThatOnesWhenItComesBack)
{
    const EntityId target = Place(Bindings(
        { Binding("hit", "test.struck", kRecordSelf, R"("cooldown": 5, "cooldown_scope": "instigator")") }));
    const EntityId known = PlaceNamed(PersistentEntityId{ 0x51 });
    const EntityId unknown = WorldState.CreateEntity();
    ASSERT_EQ(Announce(target, TestStruck{ known, Charge, {} }), 1u);
    ASSERT_EQ(Announce(target, TestStruck{ unknown, Charge, {} }), 1u);
    Tick();
    const JsonValue saved = SavedOf(target);
    ASSERT_EQ(saved.Find("bindings")->Find("hit")->Find("cooling")->AsArray().size(), 1u)
        << "nobody can come back as the one without an identity";

    const EntityId loaded = LoadedFrom(saved);
    EXPECT_EQ(Announce(loaded, TestStruck{ known, Charge, {} }), 0u);
    EXPECT_EQ(Announce(loaded, TestStruck{ PlaceNamed(PersistentEntityId{ 0x52 }), Charge, {} }), 1u);
    WorldState.DestroyEntity(known);
    EXPECT_EQ(Announce(loaded, TestStruck{ PlaceNamed(PersistentEntityId{ 0x51 }), Charge, {} }), 0u)
        << "it is the same one, with another handle";
}

TEST_F(ResponsesFixture, WhatWaitedAsItWasSavedRunsInTheSameOrderWithTheSamePayload)
{
    const std::string bindings = Bindings({ Binding("z_first", "test.used",
                R"({"commands": [{"verb": "test.record", "arguments": {"target": {"port": "user"}}}]})"),
                                            Binding("a_second", "test.struck", R"({"commands": [{"verb": "test.record",
        "arguments": {"target": {"port": "instigator"}, "direction": {"port": "point"}}}]})", R"("once": true)") });
    const EntityId target = Place(bindings);
    const EntityId a = PlaceNamed(PersistentEntityId{ 0x61 });
    const EntityId b = PlaceNamed(PersistentEntityId{ 0x62 });
    Tick();
    ASSERT_EQ(Announce(target, TestUsed{ a }), 1u);
    ASSERT_EQ(Announce(target, TestStruck{ b, Strong, { 1, 2, 3 } }), 1u);
    ASSERT_EQ(Announce(target, TestUsed{ b }), 1u);
    ASSERT_EQ(Announce(target, TestStruck{ a, Strong, {} }), 1u);
    const JsonValue saved = SavedOf(target);
    const auto play = [&] {
        Calls.clear();
        Tick();
        std::vector<EntityId> instigators;
        for (const RecordedCall& call : Calls)
            instigators.push_back(call.Target);
        EXPECT_EQ(Calls.at(1).Direction.Components[2], 3.0);
        return instigators;
    };
    const std::vector<EntityId> whole = play();
    ASSERT_EQ(whole, (std::vector<EntityId>{ a, b, b })) << "the once-binding answered its first only";

    const EntityId loaded = LoadedFrom(saved);
    EXPECT_EQ(JsonStringify(SavedOf(loaded)), JsonStringify(saved));
    EXPECT_EQ(play(), whole);
    EXPECT_NE(StateOf(loaded).Consumed, 0u);
    EXPECT_EQ(ResponseMemoryOf(WorldState).Recalled.InUse(), 0u);
}

TEST_F(ResponsesFixture, ACooldownWhoseTicksDoNotReadIsNone)
{
    for (const std::string_view ticks : { "-4", "1e30", "0.5", "\"4\"" })
    {
        const std::string cooling = std::format(R"("cooldown": 5, "cooling": [{{"remaining_ticks": {}}}])", ticks);
        const JsonValue saved = *JsonParse(
            std::format(R"({{"bindings": {}}})", Bindings({ Binding("hit", "test.struck", kRecordSelf, cooling) })));
        EXPECT_EQ(Announce(LoadedFrom(saved), TestStruck{ {}, Charge, {} }), 1u) << ticks;
    }
}

TEST_F(ResponsesFixture, WhatDoesNotReadOfWhatWasRememberedIsReportedAndTheRestIsKept)
{
    for (const std::string_view broken : {
             R"("cooling": 3)",
             R"("cooling": [{"remaining_ticks": -4}])",
             R"("waiting": [{"event": "test.is_no_more"}])" })
    {
        const std::size_t before = Lines->Count("'hit' waited for or was cooling from does not read");
        const JsonValue saved = *JsonParse(std::format(
            R"({{"bindings": {}}})",
            Bindings({ Binding("hit", "test.struck", kRecordSelf, std::format(R"("consumed": true, {})", broken)) })));
        EXPECT_NE(StateOf(LoadedFrom(saved)).Consumed, 0u) << broken;
        EXPECT_EQ(Lines->Count("'hit' waited for or was cooling from does not read"), before + 1) << broken;
    }
}

TEST_F(ResponsesFixture, WhatWasLoadedWaitsUntilItsZoneRuns)
{
    const std::string bindings = Bindings({ Binding("hit", "test.struck", kRecordSelf) });
    const EntityId target = Place(bindings);
    Tick();
    ASSERT_EQ(Announce(target, TestStruck{ target, Charge, {} }), 1u);
    const JsonValue saved = SavedOf(target);
    const StoragePartitionId zone{ 9 };
    const EntityId loaded = LoadedFrom(saved, zone);
    const EntityId gone = LoadedFrom(saved, zone);
    Tick();
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls[0].Target, target);
    EXPECT_EQ(JsonStringify(SavedOf(loaded)), JsonStringify(saved)) << "and is saved again until then";
    WorldState.DestroyEntity(gone);
    Logic.Add(zone);
    Tick();
    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[1].Target, loaded);
}

TEST_F(ResponsesFixture, AnAuthoredFormWritesNoState)
{
    const std::string bindings = Bindings({ Binding("open", "test.struck", kRecordSelf, R"("once": true)") });
    const EntityId placed = Place(bindings);
    WorldState.TryGet<Responses>(placed)->Consumed = 1u;
    WorldState.TryGet<Responses>(placed)->Disabled = 1u;

    const std::unique_ptr<IComponentSerializer> serializer = MakeResponsesSerializer();
    SceneSerializationContext context(Logging);
    JsonWriteArchive written;
    ASSERT_TRUE(serializer->Save(written, placed, WorldState, context));
    const std::string text = JsonStringify(written.TakeValue());
    EXPECT_EQ(text.find("consumed"), std::string::npos) << text;
    EXPECT_EQ(text.find("enabled"), std::string::npos) << text;
}

// ---------------------------------------------------------------------------
// One mechanism: a volume's sensor responses and an entity's behaviors.
// ---------------------------------------------------------------------------

TEST_F(ResponsesFixture, ASensorResponseAndANativeOccurrenceRunThroughTheSamePass)
{
    const EntityId entity = Place(Bindings({ Binding("walk", kAuthoredEventName<SensorEntered>, kRecordActivator),
                                             Binding("hit", "test.struck", kRecordInstigator) }));
    const EntityId walker = WorldState.CreateEntity();
    const EntityId shooter = WorldState.CreateEntity();

    ASSERT_EQ(Announce(entity, TestStruck{ shooter, Charge, {} }), 1u);
    Step({ { entity, walker } });

    ASSERT_EQ(Calls.size(), 2u);
    EXPECT_EQ(Calls[0].Target, shooter) << "the earlier admission ran first";
    EXPECT_EQ(Calls[1].Target, walker);
    EXPECT_EQ(System->Stats().Activations, 2u);
}

namespace
{
enum class TestFullRefusal : std::uint8_t
{
    None,
    ContainerFull,
};

struct FullOperation
{
    VerbAnswer Invoke(const VerbInvocation&) { return VerbAnswerOf(TestFullRefusal::ContainerFull); }
};

constexpr std::string_view kRefuseSelf = R"({"commands": [
    {"verb": "test.refuse", "arguments": {"target": {"port": "self"}}}]})";
} // namespace

template<>
struct EnumSchema<TestFullRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ TestFullRefusal::None, "none" },
        EnumValue{ TestFullRefusal::ContainerFull, "container_full" },
    };
};

TEST_F(ResponsesFixture, ARefusedCommandIsLoggedOnceByItsReasonAndAnAcceptedOneNotAtAll)
{
    System->SetLogRefusals(true);
    {
        VerbRegistrationScope scope(*Verbs, "test.reasons");
        VerbDefinition full;
        full.Name = "test.full";
        full.Arguments = RecordArguments();
        full.Refusals = VerbRefusalsOf<TestFullRefusal>();
        (void)scope.Declare(std::move(full));
        ASSERT_TRUE(scope.Commit());
    }
    FullOperation fullOperation;
    Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.full"), fullOperation));

    const EntityId pickup = Place(Bindings({ Binding("take", "test.used", R"({"commands": [
        {"verb": "test.record", "arguments": {"target": {"port": "self"}}},
        {"verb": "test.full", "arguments": {"target": {"port": "self"}}}]})") }));
    const EntityId recorder = Place(Bindings({ Binding("use", "test.used", kRecordSelf) }));
    const EntityId user = WorldState.CreateEntity();

    for (int i = 0; i < 3; ++i)
    {
        ASSERT_EQ(Announce(pickup, TestUsed{ user }), 1u);
        ASSERT_EQ(Announce(recorder, TestUsed{ user }), 1u);
        Tick();
    }

    ASSERT_EQ(Written().size(), 1u);
    EXPECT_NE(Written()[0].find(".take command 2 (test.full) refused: container_full"), std::string::npos)
        << Written()[0];
    EXPECT_EQ(System->Stats().Failed, 3u);
}

TEST_F(ResponsesFixture, TheRefusalLogHoldsABoundedSetAndSaysOnceThatItStopped)
{
    System->SetLogRefusals(true);
    const EntityId user = WorldState.CreateEntity();
    std::vector<EntityId> refusing;
    for (int i = 0; i < 267; ++i)
        refusing.push_back(Place(Bindings({ Binding("b", "test.used", kRefuseSelf) })));

    for (std::size_t i = 0; i < refusing.size(); ++i)
    {
        ASSERT_EQ(Announce(refusing[i], TestUsed{ user }), 1u);
        if (i % 100 == 99 || i + 1 == refusing.size())
            Tick();
    }

    ASSERT_EQ(Written().size(), 257u);
    EXPECT_EQ(Lines->Count("not logged"), 1u);
    EXPECT_NE(Written()[256].find("not logged"), std::string::npos) << Written()[256];
    EXPECT_EQ(System->Stats().Failed, 267u);
}

TEST_F(ResponsesFixture, TheRefusalLogIsForgottenWhenAZoneDetachesAndCanBeTurnedOff)
{
    System->SetLogRefusals(true);
    const EntityId refusing = Place(Bindings({ Binding("b", "test.used", kRefuseSelf) }));
    const EntityId user = WorldState.CreateEntity();

    ASSERT_EQ(Announce(refusing, TestUsed{ user }), 1u);
    Tick();
    ASSERT_EQ(Written().size(), 1u);

    Residency(ZoneResidencyChangeKind::Detaching, StoragePartitionId{ 7 });
    ASSERT_EQ(Announce(refusing, TestUsed{ user }), 1u);
    Tick();
    EXPECT_EQ(Written().size(), 2u) << "a refusal from before the zone left kept the next one quiet";

    ASSERT_TRUE(
        Console.SetCVarFromString("logic.responses.log_refusals", "false", { "console" }, ConsolePhase::EngineReady)
            .Succeeded());
    Residency(ZoneResidencyChangeKind::Detaching, StoragePartitionId{ 7 });
    ASSERT_EQ(Announce(refusing, TestUsed{ user }), 1u);
    Tick();
    EXPECT_EQ(Written().size(), 2u);
    EXPECT_EQ(System->Stats().Failed, 3u);
}

namespace
{
struct TakingOperation
{
    World* Entities = nullptr;
    bool Refuse = false;
    bool Answers = true;
    std::vector<EntityId> Made;
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        if (Refuse)
            return VerbAdmission::Refused;
        Made.push_back(Entities->CreateEntity());
        if (invocation.Result != nullptr && Answers)
            *invocation.Result = AuthoredValue::Entity(Made.back());
        return VerbAdmission::Accepted;
    }
};

struct EquippingOperation
{
    std::vector<EntityId> Worn;
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        EntityId entry;
        if (!invocation.Arguments->TryGetEntity(1, entry))
            return VerbAdmission::InvalidArguments;
        Worn.push_back(entry);
        return VerbAdmission::Accepted;
    }
};

class ResponsesResultFixture : public ResponsesFixture
{
protected:
    void SetUp() override
    {
        ResponsesFixture::SetUp();
        VerbRegistrationScope scope(*Verbs, "test.results");
        VerbDefinition take;
        take.Name = "test.take";
        take.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "pickup", "Pickup"));
        take.Result = AuthoredField<std::optional<EntityId>>("entry", "Entry");
        (void)scope.Declare(std::move(take));
        VerbDefinition equip;
        equip.Name = "test.equip";
        equip.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "wearer", "Wearer"));
        equip.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "entry", "Entry"));
        (void)scope.Declare(std::move(equip));
        ASSERT_TRUE(scope.Commit());
        Taking.Entities = &WorldState;
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.take"), Taking));
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.equip"), Equipping));
    }

    std::span<const std::string> DiagnosticsOf(EntityId entity)
    {
        const ResponseDefinitions& definitions = ResponseDefinitionsOf(WorldState);
        return definitions.Sequences.Diagnostics(definitions.Sets.Bindings(StateOf(entity).Set).front().Sequence);
    }

    TakingOperation Taking;
    EquippingOperation Equipping;
};

constexpr std::string_view kTakeThenEquip = R"({"commands": [
    {"verb": "test.take", "as": "taken", "arguments": {"pickup": {"port": "self"}}},
    {"verb": "test.equip", "arguments": {"wearer": {"port": "user"}, "entry": {"result": "taken"}}}]})";
} // namespace

TEST_F(ResponsesResultFixture, ATakeThenAnEquipWearsWhatTheTakeAnswered)
{
    const EntityId pickup = Place(Bindings({ Binding("take", "test.used", kTakeThenEquip) }));
    const EntityId user = WorldState.CreateEntity();

    for (int i = 0; i < 2; ++i)
    {
        ASSERT_EQ(Announce(pickup, TestUsed{ user }), 1u);
        Tick();
    }

    EXPECT_TRUE(DiagnosticsOf(pickup).empty()) << DiagnosticsOf(pickup).front();
    ASSERT_EQ(Taking.Made.size(), 2u);
    ASSERT_EQ(Equipping.Worn.size(), 2u);
    EXPECT_EQ(Equipping.Worn[0], Taking.Made[0]);
    EXPECT_EQ(Equipping.Worn[1], Taking.Made[1]) << "the second run read the first run's result";
    EXPECT_EQ(System->Stats().Failed, 0u);
}

TEST_F(ResponsesResultFixture, AnEquipWithNoResultToReadFailsNamingTheArgument)
{
    System->SetLogRefusals(true);
    const EntityId pickup = Place(Bindings({ Binding("take", "test.used", kTakeThenEquip) }));
    const EntityId user = WorldState.CreateEntity();
    ASSERT_EQ(Announce(pickup, TestUsed{ user }), 1u);
    Tick();
    Taking.Answers = false;
    ASSERT_EQ(Announce(pickup, TestUsed{ user }), 1u);
    Tick();
    Taking.Refuse = true;
    ASSERT_EQ(Announce(pickup, TestUsed{ user }), 1u);
    Tick();

    EXPECT_EQ(Equipping.Worn.size(), 1u) << "the equip ran without a result to read";
    EXPECT_EQ(System->Stats().Failed, 3u) << "an equip after a refused take did not fail";
    EXPECT_GE(Lines->Count("command 2 (test.equip) invalid argument 'entry'"), 1u);
    EXPECT_GE(Lines->Count("command 1 (test.take) refused"), 1u);
}

TEST_F(ResponsesResultFixture, AResultIsRefusedWhenItCannotBeRead)
{
    const EntityId undeclared = Place(Bindings({ Binding("b", "test.used", R"({"commands": [
        {"verb": "test.record", "as": "recorded", "arguments": {"target": {"port": "self"}}}]})") }));
    const EntityId unknown = Place(Bindings({ Binding("b", "test.used", R"({"commands": [
        {"verb": "test.equip", "arguments": {"wearer": {"port": "self"}, "entry": {"result": "taken"}}},
        {"verb": "test.take", "as": "taken", "arguments": {"pickup": {"port": "self"}}}]})") }));
    const EntityId mismatched = Place(Bindings({ Binding("b", "test.used", R"({"commands": [
        {"verb": "test.take", "as": "taken", "arguments": {"pickup": {"port": "self"}}},
        {"verb": "test.record", "arguments": {"target": {"port": "self"}, "amount": {"result": "taken"}}}]})") }));
    const EntityId twice = Place(Bindings({ Binding("b", "test.used", R"({"commands": [
        {"verb": "test.take", "as": "taken", "arguments": {"pickup": {"port": "self"}}},
        {"verb": "test.take", "as": "taken", "arguments": {"pickup": {"port": "self"}}}]})") }));
    const EntityId user = WorldState.CreateEntity();
    for (const EntityId entity : { undeclared, unknown, mismatched, twice })
        ASSERT_EQ(Announce(entity, TestUsed{ user }), 1u);
    Tick();

    const auto says = [&](EntityId entity, std::string_view text) {
        const std::span<const std::string> diagnostics = DiagnosticsOf(entity);
        return std::ranges::any_of(diagnostics,
                                   [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    EXPECT_TRUE(says(undeclared, "declares no result")) << DiagnosticsOf(undeclared).size();
    EXPECT_TRUE(says(unknown, "no earlier step names a result 'taken'"));
    EXPECT_TRUE(says(mismatched, "result 'taken' is a different kind"));
    EXPECT_TRUE(says(twice, "result 'taken' is already named"));
}

TEST_F(ResponsesFixture, ASoundAResponsePlaysIsLoggedForTheOtherMachines)
{
    constexpr std::string_view soundThenRecord = R"({"commands": [
        {"verb": "test.sound", "arguments": {"target": {"port": "self"}}, "on_failure": "stop"},
        {"verb": "test.record", "arguments": {"target": {"port": "self"}}}]})";
    const EntityId bell = PlaceSensor("sensor.enter", soundThenRecord);
    const EntityId visitor = WorldState.CreateEntity();

    // Nothing here presents a sound, so alone it is refused and stops the sequence.
    Step({ { bell, visitor } });
    EXPECT_TRUE(Calls.empty());

    CosmeticVerbLog log;
    Dispatcher->SetCosmeticLog(&log);
    Step({});
    Step({ { bell, visitor } });
    ASSERT_EQ(log.Records().size(), 1u);
    EXPECT_EQ(log.Records()[0].Verb, Verbs->Find("test.sound"));
    EXPECT_EQ(log.Records()[0].Tick, TickIndex);
    EntityId target;
    EXPECT_TRUE(log.Records()[0].Arguments.TryGetEntity(0, target));
    EXPECT_EQ(target, bell);
    EXPECT_EQ(Calls.size(), 1u);
}

namespace
{
// A machine's own way of presenting a verb: it notes which way what is shown falls.
struct ShownFalling
{
    std::vector<GravityFrame> Falls;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        EXPECT_NE(invocation.GravityFrame, nullptr);
        Falls.push_back(invocation.GravityFrame != nullptr ? *invocation.GravityFrame : GravityFrame{});
        return VerbAdmission::Accepted;
    }
};
} // namespace

// The bell hangs from something that stands on a wall. Another machine runs no response, and shows what it is sent.
TEST_F(ResponsesFixture, WhatAResponseShowsFallsAsWhatAnsweredDoesOnEveryMachine)
{
    const EntityId bell = PlaceSensor("sensor.enter", R"({"commands": [
        {"verb": "test.sound", "arguments": {"target": {"port": "self"}}}]})");
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const EntityId onTheWall = WorldState.CreateEntity();
    WorldState.AddComponent<GravityFrame>(onTheWall, wall);
    WorldState.AddComponent(bell, Parent{ onTheWall });

    ShownFalling here;
    ShownFalling there;
    VerbDispatcher otherMachine(*Verbs);
    const VerbBindingToken shownHere = Dispatcher->Bind(Verbs->Find("test.sound"), here);
    const VerbBindingToken shownThere = otherMachine.Bind(Verbs->Find("test.sound"), there);
    CosmeticVerbLog log;
    Dispatcher->SetWorld(&WorldState);
    Dispatcher->SetCosmeticLog(&log);
    Step({ { bell, WorldState.CreateEntity() } });
    ASSERT_EQ(log.Records().size(), 1u);

    const CosmeticVerbRecord& record = log.Records()[0];
    const NetWireNames names{ .IdOf = [](EntityId) { return NetEntityId{ 7 }; },
                              .EntityOf = [&](NetEntityId) { return bell; } };
    std::array<std::byte, 256> bytes;
    NetWriter writer(bytes);
    ASSERT_EQ(NetEncodeCosmeticVerb(*Verbs->Get(record.Verb), record.Arguments, record.GravityFrame, names, writer),
              NetEncodeResult::Ok);
    NetCosmeticVerb arrived;
    ASSERT_EQ(NetDecodeCosmeticVerb(writer.Written(), names, arrived), NetDecodeResult::Ok);
    ASSERT_EQ(NetRunCosmeticVerb(arrived, otherMachine), VerbAdmission::Accepted);

    ASSERT_EQ(here.Falls.size(), 1u);
    ASSERT_EQ(there.Falls.size(), 1u);
    EXPECT_TRUE(SameFrameBytes(here.Falls[0], wall));
    EXPECT_TRUE(SameFrameBytes(there.Falls[0], wall));
}
