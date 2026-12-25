#include "../net/JoinedSessions.h"
#include "RunningLogicGraphs.h"

#include <net/NetAuthoredValue.h>
#include <net/NetLastingFacts.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// How far a graph has got on the authority, as every other machine knows it.

namespace
{
// The authority's World and another machine's, which hold the same level.
class FollowedGraphs
{
public:
    FollowedGraphs()
    {
        Client.Entities.SetResource(SimulationAuthority{ .Authoritative = false });
        HostNames = NamesIn(Host.Entities);
        HostNames.IdOf = [this](EntityId entity) {
            const auto id = Replicated.find(entity);
            return id != Replicated.end() ? id->second : NetEntityId{};
        };
        ClientNames = NamesIn(Client.Entities);
        ClientNames.EntityOf = [this](NetEntityId id) {
            const auto entity = Mirrored.find(id);
            return entity != Mirrored.end() ? entity->second : EntityId{};
        };
    }

    // On both, under one identity.
    void Place(std::string_view graph, std::uint64_t identity, std::initializer_list<EntitySlot> slots = {})
    {
        (void)Host.Place(graph, slots, identity);
        (void)Client.Place(graph, slots, identity);
    }

    void Tick(int count = 1)
    {
        Host.Tick(count);
        Client.Tick(count);
        // Longer than a fact rests.
        Net.Exchange(8);
        Facts.BeginPass(Net.Now);
        Host.System->NameFacts(HostNames, [](EntityId) { return ZoneId{}; }, Host.Clock.GetTickIndex(), Facts);
        Facts.EndPass();
        (void)Facts.Publish(Net.HostSession, [](PeerId, ZoneId) { return true; });
        Net.Exchange(2);
        for (const std::vector<std::byte>& payload : std::exchange(Net.Received, {}))
            EXPECT_TRUE(Told.Receive(payload));
        Follow();
    }

    // As the authority would tell it now, in place of what it told.
    void Tell(const NetFactKey& key, std::span<const std::byte> bytes)
    {
        std::vector<std::byte> payload(bytes.size() + 64);
        NetWriter writer(payload);
        writer.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::LastingFacts));
        writer.WriteU8(1);
        writer.WriteU8(static_cast<std::uint8_t>(key.Kind));
        writer.WriteU64(key.Id);
        writer.WriteBytes(bytes, bytes.size());
        EXPECT_TRUE(Told.Receive(writer.Written()));
        Follow();
    }

    void Follow() { Client.System->Follow(Told, ClientNames, Host.Clock.GetTickIndex()); }

    static EntityId With(const RunningLogicGraphs& world, std::uint64_t identity)
    {
        return FindEntity(world.Entities, PersistentEntityId{ identity }).Entity;
    }

    // What a machine would say to someone who may use `at` now.
    static AuthoredEventAvailability Prompt(RunningLogicGraphs& world, std::uint64_t at)
    {
        return world.Events->Availability(With(world, at), LogicSignalled{ .Signal = world.Tags.FindTag("Test.Red") });
    }

    RunningLogicGraphs Host;
    RunningLogicGraphs Client;
    std::unordered_map<EntityId, NetEntityId, EntityIdHash> Replicated;
    std::map<NetEntityId, EntityId> Mirrored;
    NetWireNames HostNames;
    NetWireNames ClientNames;
    JoinedSessions Net;
    NetFactPublisher Facts;
    NetFactStore Told;

private:
    static NetWireNames NamesIn(const World& world)
    {
        return { .Tags = world.TryGetResource<GameplayTagRegistry>(),
                 .Find = [&world](PersistentEntityId identity) { return FindEntity(world, identity); } };
    }
};

constexpr std::string_view kGate = R"({"slots": [{"key": "button"}], "states": [
    {"key": "shut", "holds": [{"key": "lamp", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}}],
     "exits": [{"key": "pressed", "on_event": "logic.signalled", "at": {"slot": "button"}, "to": "open"}]},
    {"key": "open", "steps": [{"key": "begin", "on_enter": true, "next": "pause"},
                              {"key": "pause", "wait": 3, "next": "say"},
                              {"key": "say", "verb": "test.open", "arguments": {"target": {"port": "self"}}}]}]})";

// Opens for whoever signalled it first, and for nobody else.
constexpr std::string_view kKeyed = R"({"states": [{"key": "only", "steps": [
    {"key": "begin", "on_enter": true, "next": "first"},
    {"key": "first", "wait_for": "logic.signalled", "as": "who", "next": "again"},
    {"key": "again", "wait_for": "logic.signalled", "as": "now", "next": "say",
     "when": [{"value": {"result": "now", "member": "instigator"}, "equals": {"result": "who", "member": "instigator"}}]},
    {"key": "say", "verb": "test.open", "arguments": {"target": {"port": "self"}}}]}]})";
} // namespace

TEST(LogicGraphFollowing, AMachineThatIsToldAnswersWhoeverMayUseSomethingAsTheAuthorityDoes)
{
    FollowedGraphs graphs;
    (void)graphs.Host.Named(0x31);
    (void)graphs.Client.Named(0x31);
    graphs.Place(kGate, 0x10, { SlotNamed("button", { 0x31 }) });
    graphs.Client.Tick();
    AuthoredEventAvailability before = graphs.Prompt(graphs.Client, 0x31);
    EXPECT_EQ(before.Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_FALSE(before.RuntimeStateKnown) << "nothing was told yet";

    graphs.Tick();
    const EntityId there = graphs.With(graphs.Client, 0x10);
    EXPECT_EQ(graphs.Client.StateOf(there), "shut");
    EXPECT_EQ(graphs.Prompt(graphs.Client, 0x31).Readiness, AuthoredEventReadiness::Available);

    (void)graphs.Host.Signal(graphs.With(graphs.Host, 0x31));
    graphs.Tick();
    EXPECT_EQ(graphs.Client.StateOf(there), "open");
    EXPECT_EQ(graphs.Prompt(graphs.Client, 0x31).Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_TRUE(graphs.Client.Lamps.Held.empty()) << "it is only followed: nothing is held or run";
    graphs.Tick(40);
    EXPECT_EQ(graphs.Host.Doors.Opened.size(), 1u);
    EXPECT_TRUE(graphs.Client.Doors.Opened.empty());
    EXPECT_TRUE(graphs.Client.DidOn(there).empty());
}

TEST(LogicGraphFollowing, SaysWhatTheAuthoritysGraphWaitsForWithTheTimeStillLeft)
{
    FollowedGraphs graphs;
    (void)graphs.Host.Named(0x31);
    (void)graphs.Client.Named(0x31);
    graphs.Place(kGate, 0x10, { SlotNamed("button", { 0x31 }) });
    graphs.Tick();
    (void)graphs.Host.Signal(graphs.With(graphs.Host, 0x31));
    graphs.Tick(11);
    const auto lines = [&](RunningLogicGraphs& world) {
        return world.System->DescribeWaiting(graphs.With(world, 0x10));
    };
    EXPECT_EQ(lines(graphs.Client), lines(graphs.Host));
    graphs.Host.Tick(5);
    graphs.Follow();
    EXPECT_EQ(lines(graphs.Client), lines(graphs.Host)) << "and it runs down with nothing told";
}

TEST(LogicGraphFollowing, SaysWhatAFlowWaitsForThatStartedOthers)
{
    FollowedGraphs graphs;
    for (const std::uint64_t door : { 0x31, 0x32 })
    {
        (void)graphs.Host.Named(door);
        (void)graphs.Client.Named(door);
    }
    graphs.Place(R"({"slots": [{"key": "doors", "most": 4}], "states": [{"key": "only", "steps": [
        {"key": "begin", "on_enter": true, "next": "each"},
        {"key": "each", "for_each": "doors", "as": "door", "do": "pause", "next": "both"},
        {"key": "pause", "wait": 1},
        {"key": "both", "all_of": ["short", "long"]},
        {"key": "short", "wait": 0.5},
        {"key": "long", "wait_for": "logic.signalled"}]}]})",
                 0x10, { SlotNamed("doors", { 0x31, 0x32 }) });
    std::set<std::string> joined;
    for (int look = 0; look < 80; ++look)
    {
        graphs.Tick();
        const std::vector<std::string> said = graphs.Client.System->DescribeWaiting(graphs.With(graphs.Client, 0x10));
        EXPECT_EQ(said, graphs.Host.System->DescribeWaiting(graphs.With(graphs.Host, 0x10))) << "at look " << look;
        std::ranges::copy_if(said, std::inserter(joined, joined.end()),
                             [](const std::string& line) { return line.ends_with("it started"); });
    }
    EXPECT_TRUE(joined.contains("  only/both waits for 2 flows it started"));
    EXPECT_TRUE(joined.contains("  only/both waits for 1 flow it started"));
}

TEST(LogicGraphFollowing, KnowsOneSpawnedPlayerFromAnotherByWhoTheyAreHere)
{
    FollowedGraphs graphs;
    graphs.Place(kKeyed, 0x10);
    std::array<EntityId, 2> players{};
    std::array<EntityId, 2> mirrors{};
    // The mirrors are made the other way around, so that no number of one machine means the same on the other.
    for (const std::size_t i : { 0u, 1u })
        players[i] = graphs.Host.Entities.CreateEntity();
    for (const std::size_t i : { 1u, 0u })
        mirrors[i] = graphs.Client.Entities.CreateEntity();
    for (const std::size_t i : { 0u, 1u })
        graphs.Replicated[players[i]] = NetEntityId{ i + 5 };
    graphs.Mirrored[NetEntityId{ 6 }] = mirrors[1];
    graphs.Tick();
    (void)graphs.Host.Signal(graphs.With(graphs.Host, 0x10), "Test.Red", players[0]);
    graphs.Tick(2);

    const auto prompt = [&](EntityId player) {
        return graphs.Client.Events->Availability(
            graphs.With(graphs.Client, 0x10),
            LogicSignalled{ .Signal = graphs.Client.Tags.FindTag("Test.Red"), .Instigator = player });
    };
    EXPECT_EQ(prompt(mirrors[0]).Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_FALSE(prompt(mirrors[0]).RuntimeStateKnown) << "whoever it was is not here yet";

    graphs.Mirrored[NetEntityId{ 5 }] = mirrors[0];
    for (int frame = 0; frame < 16; ++frame)
        graphs.Follow();
    EXPECT_EQ(prompt(mirrors[0]).Readiness, AuthoredEventReadiness::Available);
    EXPECT_EQ(prompt(mirrors[1]).Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_TRUE(prompt(mirrors[1]).RuntimeStateKnown);
}

TEST(LogicGraphFollowing, WhetherItListensAtSomethingNotHereYetIsNotKnownAndNoOneElseIsAnyLessSure)
{
    FollowedGraphs graphs;
    const EntityId spawned = graphs.Host.Entities.CreateEntity();
    const EntityId mirror = graphs.Client.Entities.CreateEntity();
    (void)graphs.Host.Named(0x31);
    (void)graphs.Client.Named(0x31);
    graphs.Replicated[spawned] = NetEntityId{ 5 };
    (void)graphs.Host.Place(kGate, { SlotGiven("button", { spawned }) }, 0x10);
    (void)graphs.Client.Place(kGate, {}, 0x10);
    (void)graphs.Host.Place(kGate, { SlotNamed("button", { 0x31 }) }, 0x11);
    (void)graphs.Client.Place(kGate, { SlotNamed("button", { 0x31 }) }, 0x11);
    graphs.Tick();
    const auto prompt = [&](EntityId at) {
        return graphs.Client.Events->Availability(at, LogicSignalled{ .Signal = graphs.Client.Tags.FindTag("Test.Red") });
    };
    EXPECT_EQ(prompt(mirror).Readiness, AuthoredEventReadiness::Unanswered);
    EXPECT_FALSE(prompt(mirror).RuntimeStateKnown);

    graphs.Mirrored[NetEntityId{ 5 }] = mirror;
    for (int frame = 0; frame < 16; ++frame)
        graphs.Follow();
    EXPECT_EQ(prompt(mirror).Readiness, AuthoredEventReadiness::Available);
    EXPECT_TRUE(prompt(mirror).RuntimeStateKnown);
    EXPECT_TRUE(graphs.Prompt(graphs.Client, 0x31).RuntimeStateKnown);
}

TEST(LogicGraphFollowing, ATextAtTheLimitIsToldAndALongerOneIsCountedAndTheRestIsToldWithoutIt)
{
    const auto leftOut = [](std::size_t length) {
        FollowedGraphs graphs;
        graphs.Place(std::format(R"({{"parameters": [{{"key": "note", "type": "string", "default_text": "{}"}}],
                                      "variables": [{{"key": "said", "type": "string"}}],
                                      "states": [{{"key": "one", "steps": [
                                          {{"key": "begin", "on_enter": true, "next": "say"}},
                                          {{"key": "say", "set": "said", "to": {{"param": "note"}}}}]}}]}})",
                                 std::string(length, 'a')),
                     0x10);
        graphs.Tick();
        EXPECT_EQ(graphs.Client.StateOf(graphs.With(graphs.Client, 0x10)), "one");
        EXPECT_EQ(graphs.Facts.RefusedNow(), 0u);
        return graphs.Facts.LeftOutNow();
    };
    EXPECT_EQ(leftOut(kNetMaxValueTextBytes), 0u);
    EXPECT_EQ(leftOut(kNetMaxValueTextBytes + 1), 1u);
}

TEST(LogicGraphFollowing, WhatNamesAPlaceTheGraphDoesNotHaveOrEndsMidwayIsNotFollowed)
{
    FollowedGraphs graphs;
    graphs.Place(R"({"variables": [{"key": "amount", "type": "number"}], "states": [{"key": "only",
        "holds": [{"key": "lamp", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}}],
        "steps": [{"key": "begin", "on_enter": true, "next": "one"},
                  {"key": "one", "set": "amount", "to": 1, "next": "pause"}, {"key": "pause", "wait": 100}]}]})",
                 0x10);
    graphs.Tick(2);
    const EntityId there = graphs.With(graphs.Client, 0x10);
    const NetFactStore::Fact fact = graphs.Told.Of(kLogicGraphFact).front();
    const auto isFollowed = [&](std::span<const std::byte> bytes) {
        graphs.Tell(fact.Key, fact.Bytes);
        EXPECT_EQ(graphs.Client.StateOf(there), "only");
        graphs.Tell(fact.Key, bytes);
        return !Says(graphs.Client.System->DescribeWaiting(there)[1], "has not told");
    };
    constexpr std::size_t kNameBytes = 9;
    for (std::size_t length = kNameBytes; length < fact.Bytes.size(); ++length)
        EXPECT_FALSE(isFollowed(std::span(fact.Bytes).first(length))) << length;

    struct Place
    {
        const char* Of;
        std::size_t At;
    };
    constexpr Place kPlaces[] = {
        { "whether it ended", 17 },
        { "how many parts", 18 },   { "a part", 20 },          { "its state", 22 },
        { "how many flows", 24 },   { "a flow", 26 },          { "how it stands", 28 },
        { "its step", 30 },         { "its part", 32 },        { "its instance", 34 },
        { "how many holds", 48 },   { "a hold", 50 },          { "how that stands", 52 },
        { "the hold's step", 54 },  { "the hold's part", 56 }, { "the hold's instance", 58 },
        { "how many values", 60 },  { "a value", 64 },         { "its length", 68 },
    };
    for (const Place& place : kPlaces)
    {
        std::vector<std::byte> bytes = fact.Bytes;
        ASSERT_LT(place.At + 1, bytes.size());
        bytes[place.At] = bytes[place.At + 1] = std::byte{ 0xFF };
        EXPECT_FALSE(isFollowed(bytes)) << place.Of;
    }
}

TEST(LogicGraphFollowing, OneThatWasCompiledOtherwiseIsNotFollowedAndSaysSoOnce)
{
    FollowedGraphs graphs;
    (void)graphs.Host.Place(R"({"states": [{"key": "two"}]})", {}, 0x10);
    (void)graphs.Client.Place(R"({"states": [{"key": "one"}]})", {}, 0x10);
    graphs.Tick(2);
    for (int frame = 0; frame < 40; ++frame)
        graphs.Follow();
    const EntityId there = graphs.With(graphs.Client, 0x10);
    ASSERT_EQ(graphs.Client.System->DescribeWaiting(there).size(), 2u);
    EXPECT_TRUE(Says(graphs.Client.System->DescribeWaiting(there)[1], "has not told"));
    EXPECT_EQ(graphs.Client.Log.Count("compiled it otherwise"), 1u);
}

TEST(LogicGraphFollowing, WhatIsNoLongerToldIsNoLongerKnown)
{
    FollowedGraphs graphs;
    graphs.Place(R"({"states": [{"key": "one"}]})", 0x10);
    graphs.Tick();
    const EntityId there = graphs.With(graphs.Client, 0x10);
    ASSERT_EQ(graphs.Client.StateOf(there), "one");
    graphs.Host.Entities.RemoveComponent<LogicGraph>(graphs.With(graphs.Host, 0x10));
    graphs.Tick();
    EXPECT_TRUE(Says(graphs.Client.System->DescribeWaiting(there)[1], "has not told"));
}

TEST(LogicGraphFollowing, AMachineThatBecomesTheAuthorityRunsItsGraphsItself)
{
    FollowedGraphs graphs;
    graphs.Place(kGate, 0x10);
    graphs.Tick();
    graphs.Client.Entities.SetResource(SimulationAuthority{ .Authoritative = true });
    graphs.Client.Tick();
    EXPECT_EQ(graphs.Client.Lamps.Held.size(), 1u);
    EXPECT_EQ(graphs.Client.StateOf(graphs.With(graphs.Client, 0x10)), "shut");
}

TEST(LogicGraphFollowing, AGraphOnAnEntityNoOtherMachineHasIsToldToNobody)
{
    FollowedGraphs graphs;
    (void)graphs.Host.Place(R"({"states": [{"key": "one"}]})");
    graphs.Tick();
    EXPECT_EQ(graphs.Facts.Count(), 0u);
}
