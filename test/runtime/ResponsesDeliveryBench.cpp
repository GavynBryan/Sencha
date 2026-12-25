// Timings are printed, not asserted: a Debug build's numbers describe a shape.
// The queues and budgets are sized so that no admitted work is dropped or left waiting.

#include "AllocationCounter.h"
#include "../component_codegen/GoldenAuthoredApi.h"
#include "../component_codegen/GoldenAuthoredApi.sencha.h.expected"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/ResponseSet.h>
#include <logic/ResponseVerbs.h>
#include <logic/Responses.h>
#include <logic/ResponsesSystem.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
struct BenchStruck
{
    EntityId Instigator;
    GameplayTagId Attack;
};
} // namespace

template <>
struct AuthoredApiDefinition<BenchStruck>
{
    static constexpr std::string_view EventName = "bench.struck";
    static void Encode(const BenchStruck& event, AuthoredArguments& payload)
    {
        payload.Resize(2);
        payload.Set(0, AuthoredValue::Entity(event.Instigator));
        payload.Set(1, AuthoredValue::Tag(event.Attack));
    }
};

namespace
{
constexpr int kDeliveries = 10'000;
constexpr int kSubscribers = 100;

class NullOperation
{
public:
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        EntityId entity;
        Sum += invocation.Arguments->TryGetEntity(0, entity) ? entity.Index : 0;
        return Answer;
    }
    std::uint64_t Sum = 0;
    VerbAdmission Answer = VerbAdmission::Accepted;
};

class HandTouch
{
public:
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        EntityId target;
        if (!invocation.Arguments->TryGetEntity(0, target) || !Entities->IsAlive(target))
            return VerbAdmission::InvalidArguments;
        Sum += target.Index;
        return VerbAdmission::Accepted;
    }
    const World* Entities = nullptr;
    std::uint64_t Sum = 0;
};

struct Listener
{
    std::uint64_t Heard = 0;
    static void Hear(Listener& self, const AuthoredEventDelivery&) { ++self.Heard; }
};

struct Measured
{
    double AnnounceNanos = 0.0;
    double PassNanos = 0.0;
    std::size_t AnnounceAllocations = 0;
    std::size_t PassAllocations = 0;
    std::uint64_t Encoded = 0;
    ResponsesSystem::Counters Counts;
};

class DeliveryBench
{
public:
    DeliveryBench()
    {
        ComponentRegistrar registrar(Entities);
        registrar.Add<Responses>();
        Tags = &Entities.AddResource<GameplayTagRegistry>();
        Charge = *Tags->RegisterTag("Bench.Attack.Charge");
        Default = *Tags->RegisterTag("Bench.Attack.Default");

        InstallAuthoredVocabulary(Entities);
        VerbRegistrationScope verbs(*FindVerbRegistry(Entities), "bench");
        AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(Entities), "bench");
        VerbDefinition nothing;
        nothing.Name = "bench.nothing";
        nothing.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
        (void)verbs.Declare(std::move(nothing));
        VerbDefinition refuse;
        refuse.Name = "bench.refuse";
        refuse.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
        (void)verbs.Declare(std::move(refuse));
        (void)verbs.Declare(AuthoredApiDefinition<GoldenBenchVerbs>::Verbs[0].Describe());
        VerbDefinition byHand = AuthoredApiDefinition<GoldenBenchVerbs>::Verbs[0].Describe();
        byHand.Name = "bench.touch_by_hand";
        (void)verbs.Declare(std::move(byHand));
        DeclareResponseVocabulary(verbs, events);
        AuthoredEventDefinition struck;
        struck.Name = "bench.struck";
        struck.Payload.Children.push_back(MakeDataField(DataFieldKind::Entity, "instigator", "Instigator"));
        struck.Payload.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "attack", "Attack"));
        struck.Instigator = "instigator";
        (void)events.Declare(std::move(struck));
        AuthoredEventDefinition used;
        used.Name = "bench.used";
        used.Payload.Children.push_back(MakeDataField(DataFieldKind::Entity, "user", "User"));
        (void)events.Declare(std::move(used));
        EXPECT_TRUE(CommitTogether(verbs, events));

        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Entities));
        Token = Verbs->Bind(FindVerbRegistry(Entities)->Find("bench.nothing"), Nothing);
        Refusing.Answer = VerbAdmission::Refused;
        RefuseToken = Verbs->Bind(FindVerbRegistry(Entities)->Find("bench.refuse"), Refusing);
        Generated.Entities = &Entities;
        Touching.Entities = &Entities;
        GeneratedTokens = BindAuthoredApi(Verbs.get(), nullptr, Generated);
        TouchToken = Verbs->Bind(FindVerbRegistry(Entities)->Find("bench.touch_by_hand"), Touching);
        Events = std::make_unique<AuthoredEventDispatcher>(*FindAuthoredEventRegistry(Entities),
                                                           Logging.GetLogger<DeliveryBench>());
        Logic.Add(StoragePartitionId::Default());
        Events->SetCapacity(2 * kDeliveries);
        Events->SetBudget(static_cast<std::size_t>(kSubscribers + 1) * 2 * kDeliveries);
        System = &RegisterResponsesSystem(Schedule, Entities, { .Clock = Clock, .Verbs = *Verbs, .Events = *Events },
                                          Console, Logging);
        System->SetCapacity(4 * kDeliveries);
        System->SetCommandBudget(1u << 20);
        Schedule.Init();
    }

    ~DeliveryBench()
    {
        Schedule.Shutdown();
        Subscriptions.clear();
        Token.Reset();
        RefuseToken.Reset();
        GeneratedTokens.Reset();
        TouchToken.Reset();
    }

    // kDeliveries entities sharing one set, as prefab instances do; none for an empty text.
    std::vector<EntityId> Place(const char* bindings)
    {
        std::vector<EntityId> placed;
        const std::optional<JsonValue> parsed = bindings != nullptr ? JsonParse(bindings) : std::nullopt;
        for (int i = 0; i < kDeliveries; ++i)
        {
            const EntityId entity = Entities.CreateEntity();
            if (parsed)
            {
                Entities.AddComponent<Responses>(entity, Responses{});
                EXPECT_TRUE(SetResponseBindings(Entities, entity, *parsed));
            }
            placed.push_back(entity);
        }
        return placed;
    }

    void Subscribe()
    {
        const AuthoredEventHandle handle = FindAuthoredEventRegistry(Entities)->Resolve("bench.struck");
        for (int i = 0; i < kSubscribers; ++i)
            Subscriptions.push_back(Events->Subscribe<&Listener::Hear>(handle, EntityId{}, Heard));
    }

    void Pass()
    {
        Clock.EndFixedTick();
        FixedLogicContext fixed{
            .Config = Config,
            .Runtime = Runtime,
            .Time = FixedSimTime{ .DeltaSeconds = Clock.GetFixedDt(), .TickIndex = Clock.GetTickIndex() },
            .Entities = Entities,
            .Partitions = Logic,
        };
        System->FixedLogic(fixed);
    }

    // One round warms every buffer; the second is measured.
    Measured Run(const std::vector<EntityId>& subjects, GameplayTagId attack)
    {
        Measured measured;
        for (int round = 0; round < 2; ++round)
        {
            Pass();
            const ResponsesSystem::Counters before = System->Stats();
            const std::size_t allocations = AllocationCount();
            const std::uint64_t encoded = Events->EncodedCount();
            const auto start = std::chrono::steady_clock::now();
            for (const EntityId subject : subjects)
                (void)Events->Announce(subject, BenchStruck{ subject, attack });
            const auto announced = std::chrono::steady_clock::now();
            measured.AnnounceAllocations = AllocationCount() - allocations;
            measured.Encoded = Events->EncodedCount() - encoded;
            Waiting = Events->Queued();
            EXPECT_EQ(Events->Drain(Clock.GetTickIndex()).Remaining, 0u) << "a subscriber was left waiting";

            const std::size_t passAllocations = AllocationCount();
            const auto passing = std::chrono::steady_clock::now();
            Pass();
            const auto ran = std::chrono::steady_clock::now();
            measured.PassAllocations = AllocationCount() - passAllocations;
            measured.AnnounceNanos = std::chrono::duration<double, std::nano>(announced - start).count() / kDeliveries;
            measured.PassNanos = std::chrono::duration<double, std::nano>(ran - passing).count() / kDeliveries;
            const ResponsesSystem::Counters& after = System->Stats();
            measured.Counts = ResponsesSystem::Counters{
                .Offered = after.Offered - before.Offered,
                .Admitted = after.Admitted - before.Admitted,
                .Gated = after.Gated - before.Gated,
                .Activations = after.Activations - before.Activations,
                .Invoked = after.Invoked - before.Invoked,
                .Failed = after.Failed - before.Failed,
                .Refused = after.Refused - before.Refused,
                .Abandoned = after.Abandoned - before.Abandoned,
            };
            EXPECT_EQ(System->Pending(), 0u) << "admitted work was left waiting";
        }
        return measured;
    }

    LoggingProvider Logging;
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    ConsoleRegistry Console;
    World Entities;
    StoragePartitionSet Logic;
    EngineSchedule Schedule;
    FixedSimulationLoop Clock;
    GameplayTagRegistry* Tags = nullptr;
    GameplayTagId Charge;
    GameplayTagId Default;
    std::unique_ptr<VerbDispatcher> Verbs;
    std::unique_ptr<AuthoredEventDispatcher> Events;
    NullOperation Nothing;
    VerbBindingToken Token;
    NullOperation Refusing;
    VerbBindingToken RefuseToken;
    GoldenBenchVerbs Generated;
    AuthoredApiBindings GeneratedTokens;
    HandTouch Touching;
    VerbBindingToken TouchToken;
    Listener Heard;
    // What the last round left for the subscribers to hear.
    std::size_t Waiting = 0;
    std::vector<AuthoredEventSubscription> Subscriptions;
    ResponsesSystem* System = nullptr;
};

void Report(const char* name, const Measured& m)
{
    std::printf("[responses bench] %-34s announce %8.1f ns  pass %8.1f ns  allocs announce %zu pass %zu  "
                "offered %llu admitted %llu encoded %llu gated %llu ran %llu invoked %llu "
                "refused %llu\n",
                name, m.AnnounceNanos, m.PassNanos, m.AnnounceAllocations, m.PassAllocations,
                static_cast<unsigned long long>(m.Counts.Offered), static_cast<unsigned long long>(m.Counts.Admitted),
                static_cast<unsigned long long>(m.Encoded), static_cast<unsigned long long>(m.Counts.Gated),
                static_cast<unsigned long long>(m.Counts.Activations),
                static_cast<unsigned long long>(m.Counts.Invoked), static_cast<unsigned long long>(m.Counts.Refused));
}

constexpr const char* kOtherEvent = R"({"use": {"on": "bench.used", "sequence": {"commands": []}}})";
constexpr const char* kConditionFails = R"({"hit": {"on": "bench.struck", "sequence": {
    "conditions": [{"tag": "attack", "tags": {"any": ["Bench.Attack.Charge"]}}],
    "commands": [{"verb": "bench.nothing", "arguments": {"target": {"port": "self"}}}]}}})";
constexpr const char* kCommandsRun = R"({"hit": {"on": "bench.struck", "sequence": {
    "commands": [{"verb": "bench.nothing", "arguments": {"target": {"port": "self"}}}]}}})";
constexpr const char* kHeardAnywhere = R"({"hit": {"on": "bench.struck", "from": "anywhere", "sequence": {
    "commands": [{"verb": "bench.nothing", "arguments": {"target": {"port": "self"}}}]}}})";
constexpr const char* kTouchedByHand = R"({"hit": {"on": "bench.struck", "sequence": {
    "commands": [{"verb": "bench.touch_by_hand", "arguments": {"target": {"port": "self"}}}]}}})";
constexpr const char* kTouchedGenerated = R"({"hit": {"on": "bench.struck", "sequence": {
    "commands": [{"verb": "test.bench.touch", "arguments": {"target": {"port": "self"}}}]}}})";
constexpr const char* kCommandsRefused = R"({"hit": {"on": "bench.struck", "sequence": {
    "commands": [{"verb": "bench.refuse", "arguments": {"target": {"port": "self"}}}]}}})";

void RunAll(bool subscribed)
{
    DeliveryBench bench;
    if (subscribed)
        bench.Subscribe();
    const char* suffix = subscribed ? " +100 subscribers" : "";
    const std::uint64_t heard = subscribed ? kDeliveries : 0;

    const Measured none = bench.Run(bench.Place(nullptr), bench.Charge);
    Report((std::string("no Responses") + suffix).c_str(), none);
    EXPECT_EQ(none.Counts.Offered, 0u);
    EXPECT_EQ(none.Encoded, heard);
    EXPECT_EQ(none.AnnounceAllocations, 0u) << "an announcement at an entity without responses allocated";

    const Measured other = bench.Run(bench.Place(kOtherEvent), bench.Charge);
    Report((std::string("Responses, no matching event") + suffix).c_str(), other);
    EXPECT_EQ(other.Counts.Offered, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(other.Encoded, heard) << "an event no binding answers was encoded for one";
    EXPECT_EQ(other.Counts.Admitted, 0u);
    EXPECT_EQ(other.AnnounceAllocations, 0u);

    const Measured gated = bench.Run(bench.Place(kConditionFails), bench.Default);
    Report((std::string("match, condition fails") + suffix).c_str(), gated);
    EXPECT_EQ(gated.Encoded, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(gated.Counts.Admitted, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(gated.Counts.Gated, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(gated.Counts.Refused, 0u);
    EXPECT_EQ(gated.AnnounceAllocations, 0u) << "a warmed announcement that was answered allocated";
    EXPECT_EQ(gated.PassAllocations, 0u) << "a warmed pass of failing conditions allocated";

    const Measured ran = bench.Run(bench.Place(kCommandsRun), bench.Charge);
    Report((std::string("match, commands run") + suffix).c_str(), ran);
    EXPECT_EQ(ran.Counts.Activations, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(ran.Counts.Invoked, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(ran.Counts.Refused, 0u);
    EXPECT_EQ(ran.AnnounceAllocations, 0u);
    EXPECT_EQ(ran.PassAllocations, 0u) << "a warmed pass that runs commands allocated";

    for (const auto& [name, bindings] : { std::pair{ "match, hand reader runs", kTouchedByHand },
                                          std::pair{ "match, generated adapter runs", kTouchedGenerated } })
    {
        const Measured touched = bench.Run(bench.Place(bindings), bench.Charge);
        Report((std::string(name) + suffix).c_str(), touched);
        EXPECT_EQ(touched.Counts.Invoked, static_cast<std::uint64_t>(kDeliveries)) << name;
        EXPECT_EQ(touched.Counts.Refused, 0u) << name;
        EXPECT_EQ(touched.PassAllocations, 0u) << name << ": a warmed pass that runs commands allocated";
    }

    bench.System->SetLogRefusals(true);
    const Measured refused = bench.Run(bench.Place(kCommandsRefused), bench.Charge);
    Report((std::string("match, command refused, logged") + suffix).c_str(), refused);
    EXPECT_EQ(refused.Counts.Failed, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(refused.AnnounceAllocations, 0u);
    EXPECT_EQ(refused.PassAllocations, 0u) << "a warmed pass of refusals already logged allocated";

    EXPECT_EQ(bench.Waiting, heard);
    EXPECT_EQ(bench.Events->OccurrencesHeld(), 0u);
}
} // namespace

TEST(ResponsesDeliveryBench, AnAnnouncementCostsWhatIsAnswered)
{
    RunAll(false);
}

TEST(ResponsesDeliveryBench, SubscribersShareTheOneEncoding)
{
    RunAll(true);
}

// Every binding answered here belongs to one entity, listening for whatever happens to any of the subjects.
TEST(ResponsesDeliveryBench, OneListenerAnywhereAnswersEverySubject)
{
    DeliveryBench bench;
    const std::optional<JsonValue> listening = JsonParse(kHeardAnywhere);
    ASSERT_TRUE(listening.has_value());
    const EntityId listener = bench.Entities.CreateEntity();
    bench.Entities.AddComponent<Responses>(listener, Responses{});
    ASSERT_TRUE(SetResponseBindings(bench.Entities, listener, *listening));

    const Measured ran = bench.Run(bench.Place(nullptr), bench.Charge);
    Report("one listener, anywhere", ran);
    EXPECT_EQ(ran.Counts.Offered, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(ran.Counts.Invoked, static_cast<std::uint64_t>(kDeliveries));
    EXPECT_EQ(ran.AnnounceAllocations, 0u);
    EXPECT_EQ(ran.PassAllocations, 0u);
}
