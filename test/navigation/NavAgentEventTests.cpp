// navigation.arrived and navigation.failed, as whoever listens at the agent hears them.

#include "NavAgentHarness.h"

#include <authored/AuthoredApi.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/logging/LoggingProvider.h>
#include <navigation/NavigationEvents.h>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{
struct EndOfAnOrder
{
    std::string_view Event;
    EntityId Agent{};
    EntityId Subject{};
    std::string Reason{};
    friend bool operator==(const EndOfAnOrder&, const EndOfAnOrder&) = default;
};

struct EndsHeard
{
    void Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt&)
    {
        const HeldOccurrence held = announcement.Hold();
        const bool arrived = held->At.Event == Arrived;
        EndOfAnOrder end{ .Event = arrived ? "arrived" : "failed", .Agent = held->At.Source };
        std::string_view reason;
        if (!arrived && held->Payload.TryGetEnum(0, reason))
            end.Reason = reason;
        EXPECT_TRUE(held->Payload.TryGetEntity(arrived ? 0 : 1, end.Subject));
        Ends.push_back(end);
    }

    AuthoredEventId Arrived;
    std::vector<EndOfAnOrder> Ends;
};

class NavAgentEvents : public ::testing::Test
{
protected:
    NavAgentHarness& Walk(const NavTestGeometry& geometry)
    {
        Harness = std::make_unique<NavAgentHarness>(geometry);
        World& world = Harness->Entities();
        InstallAuthoredVocabulary(world);
        AuthoredEventRegistry& registry = *FindAuthoredEventRegistry(world);
        AuthoredEventRegistrationScope declared(registry, "engine");
        DeclareAuthoredEvent<NavigationArrived>(declared);
        DeclareAuthoredEvent<NavigationFailed>(declared);
        EXPECT_TRUE(declared.Commit());
        Events = std::make_unique<AuthoredEventDispatcher>(registry, Logging.GetLogger<NavAgentEvents>());
        Heard.Arrived = registry.Find(kAuthoredEventName<NavigationArrived>);
        Hearing = Events->Receive<&EndsHeard::Take>(Heard);
        Harness->Agents().SetEvents(Events.get());
        return *Harness;
    }

    void Settle(EntityId agent)
    {
        EXPECT_TRUE(Harness->StepUntil([&] { return Harness->HasEnded(agent); }, 60 * 30));
        for (int tick = 0; tick < 30; ++tick)
            Harness->Step();
    }

    NavRequestState SaveOnceOverAndLoad(NavAgentHarness& harness, Vec3d to)
    {
        const Vec3d start(2.0f, 0.0f, 5.0f);
        const EntityId agent = harness.SpawnAgent(start);
        (void)harness.GoTo(agent, to);
        Settle(agent);
        const JsonValue saved = harness.SaveOrder(agent);
        harness.Entities().DestroyEntity(agent);
        Heard.Ends.clear();

        const EntityId loaded = harness.SpawnAgent(start);
        harness.LoadOrder(loaded, saved);
        EXPECT_NE(ReadLatestNavigation(harness.Entities(), loaded).Phase, NavAgentPhase::Planning)
            << "over, though navigation has not looked at it yet";
        for (int tick = 0; tick < 30; ++tick)
            harness.Step();
        EXPECT_TRUE(Heard.Ends.empty());
        EXPECT_LE(NavPlanarDistance(harness.Position(loaded), start), 0.1f) << "it set off again";
        return ReadLatestNavigation(harness.Entities(), loaded);
    }

    LoggingProvider Logging;
    std::unique_ptr<NavAgentHarness> Harness;
    std::unique_ptr<AuthoredEventDispatcher> Events;
    EndsHeard Heard;
    AuthoredEventReceiverToken Hearing;
};
} // namespace

TEST_F(NavAgentEvents, ReachingAPointIsAnnouncedOnce)
{
    NavAgentHarness& harness = Walk(LongHall());
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f));
    (void)harness.GoTo(agent, Vec3d(8.0f, 0.0f, 5.0f));
    Settle(agent);
    EXPECT_EQ(Heard.Ends, (std::vector{ EndOfAnOrder{ .Event = "arrived", .Agent = agent } }));
}

TEST_F(NavAgentEvents, ReachingAnEntityNamesItAndFollowingItIsNotTheEnd)
{
    NavAgentHarness& harness = Walk(LongHall());
    const EntityId marker = harness.SpawnMarker(Vec3d(8.0f, 0.0f, 5.0f));
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f));
    (void)RequestNavigation(harness.Entities(), agent, NavDestination::AtEntity(marker));
    Settle(agent);
    const EndOfAnOrder reached{ .Event = "arrived", .Agent = agent, .Subject = marker };
    EXPECT_EQ(Heard.Ends, (std::vector{ reached }));

    (void)RequestNavigation(harness.Entities(), agent, NavDestination::AtEntity(marker, true));
    ASSERT_TRUE(harness.StepUntil([&] { return harness.Progress(agent).Phase == NavAgentPhase::Holding; }, 60));
    EXPECT_EQ(Heard.Ends.size(), 1u) << "it keeps up, so its order is not over";

    harness.Entities().DestroyEntity(marker);
    harness.Step();
    ASSERT_EQ(Heard.Ends.size(), 2u);
    EXPECT_EQ(Heard.Ends[1],
              (EndOfAnOrder{ .Event = "failed", .Agent = agent, .Subject = marker, .Reason = "target_lost" }));
}

TEST_F(NavAgentEvents, WhatCannotBeReachedSaysWhy)
{
    NavAgentHarness& harness = Walk(TwoIslands());
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f));
    (void)harness.GoTo(agent, Vec3d(18.0f, 0.0f, 5.0f));
    Settle(agent);
    EXPECT_EQ(Heard.Ends, (std::vector{ EndOfAnOrder{ .Event = "failed", .Agent = agent, .Reason = "no_path" } }));
}

TEST_F(NavAgentEvents, AnOrderReplacedOrStoppedAnnouncesNothing)
{
    NavAgentHarness& harness = Walk(LongHall());
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f));
    (void)harness.GoTo(agent, Vec3d(38.0f, 0.0f, 5.0f));
    for (int tick = 0; tick < 30; ++tick)
        harness.Step();
    (void)harness.GoTo(agent, Vec3d(36.0f, 0.0f, 5.0f));
    for (int tick = 0; tick < 30; ++tick)
        harness.Step();
    (void)CancelNavigation(harness.Entities(), agent);
    Settle(agent);
    EXPECT_TRUE(Heard.Ends.empty());
}

TEST_F(NavAgentEvents, AnOrderThatHadArrivedWhenItWasSavedStaysOver)
{
    const NavRequestState loaded = SaveOnceOverAndLoad(Walk(LongHall()), Vec3d(8.0f, 0.0f, 5.0f));
    EXPECT_EQ(loaded.Phase, NavAgentPhase::Arrived);
}

TEST_F(NavAgentEvents, AnOrderThatHadFailedWhenItWasSavedStaysOver)
{
    const NavRequestState loaded = SaveOnceOverAndLoad(Walk(TwoIslands()), Vec3d(18.0f, 0.0f, 5.0f));
    EXPECT_EQ(loaded.Phase, NavAgentPhase::Failed);
    EXPECT_EQ(loaded.Failure, NavAgentFailure::NoPath);
}

TEST_F(NavAgentEvents, AnOrderIsWalkedWhenItIsLoadedOverOneThatIsOver)
{
    NavAgentHarness& harness = Walk(LongHall());
    const EntityId sent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 3.0f));
    (void)harness.GoTo(sent, Vec3d(12.0f, 0.0f, 7.0f));
    const JsonValue saved = harness.SaveOrder(sent);

    const EntityId arrived = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 7.0f));
    (void)harness.GoTo(arrived, Vec3d(6.0f, 0.0f, 7.0f));
    Settle(arrived);
    harness.LoadOrder(arrived, saved);
    EXPECT_EQ(ReadLatestNavigation(harness.Entities(), arrived).Phase, NavAgentPhase::Planning);
    harness.Step();
    Settle(arrived);
    EXPECT_LE(NavPlanarDistance(harness.Position(arrived), Vec3d(12.0f, 0.0f, 7.0f)), 1.0f);
}

TEST_F(NavAgentEvents, AnOldOrderStaysReplacedAfterOneThatGoesNowhereIsLoaded)
{
    NavAgentHarness& harness = Walk(LongHall());
    const JsonValue nowhere = harness.SaveOrder(harness.SpawnAgent(Vec3d(2.0f, 0.0f, 3.0f)));

    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 7.0f));
    const NavRequestId first = harness.GoTo(agent, Vec3d(6.0f, 0.0f, 7.0f));
    Settle(agent);
    harness.LoadOrder(agent, nowhere);
    harness.Step();
    (void)harness.GoTo(agent, Vec3d(12.0f, 0.0f, 7.0f));
    EXPECT_EQ(ReadNavigation(harness.Entities(), agent, first).Standing, NavRequestStanding::Superseded);
}

TEST_F(NavAgentEvents, AnOrderThatWasOverStopsTheWalkItIsLoadedOver)
{
    NavAgentHarness& harness = Walk(LongHall());
    const EntityId taken = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 3.0f));
    (void)harness.GoTo(taken, Vec3d(38.0f, 0.0f, 3.0f));
    harness.Entities().TryGet<GameplayTagContainer>(taken)->Grant(harness.Tag("movement.controlled"));
    harness.Step();
    ASSERT_EQ(harness.Progress(taken).Failure, NavAgentFailure::TakenOverByInput);
    const JsonValue saved = harness.SaveOrder(taken);

    // Nobody controls this one, whatever ended the order it is given.
    const EntityId walker = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 7.0f));
    (void)harness.GoTo(walker, Vec3d(38.0f, 0.0f, 7.0f));
    ASSERT_TRUE(harness.StepUntil([&] { return !harness.AsksForNothing(walker); }, 60));
    harness.LoadOrder(walker, saved);
    harness.Step();
    EXPECT_TRUE(harness.HasEnded(walker));
    EXPECT_TRUE(harness.AsksForNothing(walker));
}
