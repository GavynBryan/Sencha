#include "PresentingMachines.h"

#include <net/NetHeldVerbs.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

// A hold the authority's own content takes to show something: every other machine shows it for as long.

namespace
{
struct HoldingMachines : JoinedMachines
{
    void Share(int frames = 2)
    {
        ++Tick;
        Facts.BeginPass(Now);
        NetNameHeldVerbs(Host.Dispatcher.HeldNow(), Host.Verbs, HostNames, [](EntityId) { return ZoneId{}; }, Facts);
        Facts.EndPass();
        (void)Facts.Publish(HostSession, [](PeerId, ZoneId) { return true; });
        Exchange(frames);
        for (const std::vector<std::byte>& payload : std::exchange(Received, {}))
            EXPECT_TRUE(Told.Receive(payload));
        Show();
    }

    void Show() { Presenter.Present(Client.WorldState, Client.Dispatcher, ClientNames, Told, Tick); }

    [[nodiscard]] std::vector<std::string> ShownHere() const
    {
        std::vector<std::string> sounds;
        for (const LoopedSound& looped : Client.Looped)
            sounds.push_back(looped.Is.Sound);
        return sounds;
    }

    NetFactPublisher Facts;
    NetFactStore Told;
    NetHeldVerbPresenter Presenter;
    std::uint64_t Tick = 0;
};

using Sounds = std::vector<std::string>;
} // namespace

TEST(NetHeldVerbs, AHoldOfTheAuthorityIsHeldEverywhereUntilItIsLetGo)
{
    HoldingMachines machines;
    const LeaseOwner graph{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    EXPECT_TRUE(machines.Host.Loop("storm", graph).Accepted());
    machines.Share();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "storm" }));
    machines.Share();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "storm" })) << "and it is taken once";

    (void)machines.Host.Dispatcher.ReleaseLease(machines.Host.Verbs.Find("test.loop"), graph);
    machines.Share();
    EXPECT_TRUE(machines.ShownHere().empty());
    EXPECT_EQ(machines.Presenter.ShownNow(), 0u);
}

// The authority's tick is no time here: what eases in by it would be hidden, or over, for as long as the two differ.
TEST(NetHeldVerbs, OneIsTakenAtNoTickOfTheAuthoritys)
{
    HoldingMachines machines;
    machines.Tick = 36'000;
    const LeaseOwner graph{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    EXPECT_TRUE(machines.Host.Loop("storm", graph).Accepted());
    machines.Share();
    ASSERT_EQ(machines.Client.Looped.size(), 1u);
    EXPECT_EQ(machines.Client.Looped.front().Tick, 0u);
}

TEST(NetHeldVerbs, AMachineThatShowsNothingItselfStillHoldsForTheRest)
{
    HoldingMachines machines;
    machines.Host.Tokens.clear();
    const LeaseOwner graph{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    EXPECT_TRUE(machines.Host.Loop("storm", graph).Accepted());
    machines.Share();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "storm" }));
}

TEST(NetHeldVerbs, OneTakenAgainOtherwiseReplacesWhatIsShown)
{
    HoldingMachines machines;
    const LeaseOwner graph{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    (void)machines.Host.Loop("rain", graph);
    machines.Share();
    machines.Exchange(10);
    (void)machines.Host.Loop("storm", graph);
    machines.Share();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "storm" }));
}

TEST(NetHeldVerbs, OnlyWhatTheAuthorityHoldsAloneIsSent)
{
    HoldingMachines machines;
    const LeaseOwner ability{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    (void)machines.Host.Loop("cast", ability, {}, false);
    machines.Share();
    EXPECT_TRUE(machines.ShownHere().empty()) << "each machine shows a replicated ability by itself";
}

TEST(NetHeldVerbs, OneOnAnEntityThatIsNotHereIsShownOnceItIsAndAgainOnceItComesBack)
{
    HoldingMachines machines;
    const LeaseOwner graph{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    (void)machines.Host.Loop("hum", graph, AuthoredValue::Entity(machines.Host.Placed(77)));
    machines.Share();
    EXPECT_TRUE(machines.ShownHere().empty());

    const EntityId lamp = machines.Client.Placed(77);
    machines.Show();
    ASSERT_EQ(machines.Client.Looped.size(), 1u);
    EXPECT_EQ(machines.Client.Looped.front().Is.Target, lamp);

    machines.Client.WorldState.DestroyEntity(lamp);
    machines.Show();
    EXPECT_TRUE(machines.ShownHere().empty());
    const EntityId again = machines.Client.Placed(77);
    machines.Show();
    ASSERT_EQ(machines.Client.Looped.size(), 1u);
    EXPECT_EQ(machines.Client.Looped.front().Is.Target, again);
}

TEST(NetHeldVerbs, OneRefusedHereIsAskedForAgainAboutASecondLaterOrAsSoonAsItIsToldOtherwise)
{
    HoldingMachines machines;
    const LeaseOwner graph{ .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 };
    machines.Client.Answers = VerbAdmission::Refused;
    (void)machines.Host.Loop("rain", graph);
    machines.Share();
    EXPECT_EQ(machines.Presenter.RefusedNow(), 1u);
    const int asked = machines.Client.TimesAsked;
    machines.Tick += kRefusedHoldRetryTicks - 1;
    machines.Show();
    EXPECT_EQ(machines.Client.TimesAsked, asked);
    ++machines.Tick;
    machines.Show();
    EXPECT_EQ(machines.Client.TimesAsked, asked + 1);
    EXPECT_EQ(machines.Presenter.RefusedNow(), 1u) << "and it is counted all the while";

    machines.Client.Answers = VerbAdmission::Accepted;
    machines.Tick += kRefusedHoldRetryTicks;
    machines.Show();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "rain" }));
    EXPECT_EQ(machines.Presenter.RefusedNow(), 0u);

    machines.Client.Answers = VerbAdmission::Refused;
    machines.Exchange(10);
    (void)machines.Host.Loop("hail", graph);
    machines.Share();
    EXPECT_TRUE(machines.ShownHere().empty()) << "what it takes the place of is not left on";
    EXPECT_EQ(machines.Client.Dispatcher.HeldNow().size(), 0u);
    machines.Client.Answers = VerbAdmission::Accepted;
    machines.Exchange(10);
    (void)machines.Host.Loop("storm", graph);
    machines.Share();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "storm" }));
}

TEST(NetHeldVerbs, AVerbThisBuildDoesNotDeclareIsRefusedAndOneOnAnEntityToComeIsNot)
{
    HoldingMachines machines;
    VerbRegistrationScope later(machines.Host.Verbs, "later");
    VerbDefinition glow = Verb("later.glow", AuthoredScope::Cosmetic, VerbKind::Lease);
    glow.HeldOn = 1;
    (void)later.Declare(std::move(glow));
    ASSERT_TRUE(later.Commit());
    machines.Host.Tokens.push_back(machines.Host.Dispatcher.Bind(machines.Host.Verbs.Find("later.glow"), machines.Host));
    const EntityId holder = machines.Host.WorldState.CreateEntity();
    EXPECT_TRUE(machines.Host.Dispatcher
                    .AcquireLease(machines.Host.BindingOf("glow", {}, "later.glow"), {}, { .Entity = holder, .Key = 1 },
                                  { .Tick = 1, .RelayToPeers = true })
                    .Accepted());
    (void)machines.Host.Loop("hum", { .Entity = holder, .Key = 2 }, AuthoredValue::Entity(machines.Host.Placed(77)));
    machines.Share();
    EXPECT_EQ(machines.Presenter.RefusedNow(), 1u) << "the one it does not declare";
    (void)machines.Client.Placed(77);
    machines.Show();
    EXPECT_EQ(machines.ShownHere(), (Sounds{ "hum" }));
    EXPECT_EQ(machines.Presenter.RefusedNow(), 1u);
}

TEST(NetHeldVerbs, WhatIsHeldEndsWithTheSession)
{
    HoldingMachines machines;
    (void)machines.Host.Loop("storm", { .Entity = machines.Host.WorldState.CreateEntity(), .Key = 1 });
    machines.Share();
    ASSERT_FALSE(machines.ShownHere().empty());
    machines.Told.Clear();
    machines.Show();
    EXPECT_TRUE(machines.ShownHere().empty());
}
