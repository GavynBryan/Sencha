#include "AllocationCounter.h"

#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/VerbBindingCompiler.h>
#include <authored/VerbDispatcher.h>
#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Hand-written companions, shaped like generated ones.
struct TestRotated
{
};
template<>
struct AuthoredApiDefinition<TestRotated>
{
    static constexpr std::string_view EventName = "test.rotated";
    static void Encode(const TestRotated&, AuthoredArguments& payload) { payload.Resize(0); }
};

struct TestPing
{
    std::int64_t Count = 0;
};
template<>
struct AuthoredApiDefinition<TestPing>
{
    static constexpr std::string_view EventName = "test.ping";
    static void Encode(const TestPing& event, AuthoredArguments& payload)
    {
        payload.Resize(1);
        payload.Set(0, AuthoredValue::Int(event.Count));
    }
};

struct TestOther
{
};
template<>
struct AuthoredApiDefinition<TestOther>
{
    static constexpr std::string_view EventName = "test.other";
    static void Encode(const TestOther&, AuthoredArguments& payload) { payload.Resize(0); }
};

// Never declared into the catalog under test.
struct TestUndeclared
{
};
template<>
struct AuthoredApiDefinition<TestUndeclared>
{
    static constexpr std::string_view EventName = "test.undeclared";
    static void Encode(const TestUndeclared&, AuthoredArguments& payload) { payload.Resize(0); }
};

namespace
{
[[nodiscard]] AuthoredEventDefinition Event(std::string name, bool counted = false)
{
    AuthoredEventDefinition definition;
    definition.Name = std::move(name);
    if (counted)
    {
        DataFieldSchema count;
        count.Key = "count";
        count.Kind = DataFieldKind::Int;
        definition.Payload.Children.push_back(std::move(count));
    }
    return definition;
}

struct Listener
{
    int Tag = 0;
    std::vector<int>* Order = nullptr;
    std::vector<AuthoredEventDelivery> Heard{};

    static void Deliver(Listener& self, const AuthoredEventDelivery& delivery)
    {
        self.Heard.push_back(delivery);
        if (self.Order != nullptr)
            self.Order->push_back(self.Tag);
    }
};

class AuthoredEventDispatchTest : public ::testing::Test
{
protected:
    using enum AuthoredAnnounceOutcome;

    void SetUp() override
    {
        AuthoredEventRegistrationScope scope(Registry, "test");
        (void)scope.Declare(Event("test.rotated"));
        (void)scope.Declare(Event("test.ping", true));
        (void)scope.Declare(Event("test.other"));
        ASSERT_TRUE(scope.Commit());
        Rotated = Registry.Find("test.rotated");
        Ping = Registry.Find("test.ping");
        Other = Registry.Find("test.other");
        RotatedEvent = Registry.Resolve("test.rotated");
        PingEvent = Registry.Resolve("test.ping");
        OtherEvent = Registry.Resolve("test.other");
        Events.emplace(Registry, Logging.GetLogger<AuthoredEventDispatchTest>());
    }

    LoggingProvider Logging;
    AuthoredEventRegistry Registry;
    AuthoredEventId Rotated;
    AuthoredEventId Ping;
    AuthoredEventId Other;
    AuthoredEventHandle RotatedEvent;
    AuthoredEventHandle PingEvent;
    AuthoredEventHandle OtherEvent;
    std::optional<AuthoredEventDispatcher> Events;
};
} // namespace

TEST_F(AuthoredEventDispatchTest, AnnouncingOnlyQueuesForSubscribers)
{
    Listener listener;
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, listener);
    ASSERT_EQ(Events->Announce(EntityId{}, TestOther{}).Outcome, Heard);
    EXPECT_TRUE(listener.Heard.empty()) << "a subscriber ran inside Announce";
    EXPECT_EQ(Events->Queued(), 1u);

    const AuthoredEventDrainResult result = Events->Drain(7);
    EXPECT_EQ(result.Delivered, 1u);
    ASSERT_EQ(listener.Heard.size(), 1u);
    EXPECT_EQ(listener.Heard.front().Tick, 7u);
}

TEST_F(AuthoredEventDispatchTest, OccurrencesAreFirstInFirstOutAndSubscribersHearInSubscriptionOrder)
{
    std::vector<int> order;
    Listener first{ .Tag = 1, .Order = &order };
    Listener second{ .Tag = 2, .Order = &order };
    AuthoredEventSubscription a = Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, first);
    AuthoredEventSubscription b = Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, second);

    (void)Events->Announce(EntityId{}, TestPing{ .Count = 10 });
    (void)Events->Announce(EntityId{}, TestPing{ .Count = 20 });
    (void)Events->Drain(1);

    EXPECT_EQ(order, (std::vector<int>{ 1, 2, 1, 2 }));
    ASSERT_EQ(first.Heard.size(), 2u);
    EXPECT_LT(first.Heard[0].Sequence.Value, first.Heard[1].Sequence.Value);
}

TEST_F(AuthoredEventDispatchTest, ASourceFilterHearsOnlyItsEntity)
{
    const EntityId a{ .Index = 1, .Generation = 1 };
    const EntityId b{ .Index = 2, .Generation = 1 };
    Listener onlyA;
    Listener everyone;
    AuthoredEventSubscription filtered = Events->Subscribe<&Listener::Deliver>(OtherEvent, a, onlyA);
    AuthoredEventSubscription open = Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, everyone);

    (void)Events->Announce(a, TestOther{});
    (void)Events->Announce(b, TestOther{});
    (void)Events->Drain(1);
    ASSERT_EQ(onlyA.Heard.size(), 1u);
    EXPECT_EQ(onlyA.Heard.front().Source, a);
    EXPECT_EQ(everyone.Heard.size(), 2u);
}

namespace
{
// Acts immediately, then announces it.
class Rotator
{
public:
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        EntityId target;
        if (!invocation.Arguments->TryGetEntity(0, target))
            return VerbAdmission::InvalidArguments;
        Rotations.push_back(Rotation{ target, invocation.Id, invocation.Parent });
        (void)Events->Announce(target, TestRotated{}, { .Cause = invocation.Id });
        return VerbAdmission::Accepted;
    }

    struct Rotation
    {
        EntityId Target;
        InvocationId Id;
        InvocationId Parent;
    };
    AuthoredEventDispatcher* Events = nullptr;
    std::vector<Rotation> Rotations;
};

// Reacts through the verb dispatcher, as a compiled graph would.
struct Reaction
{
    VerbDispatcher* Verbs = nullptr;
    const CompiledVerbBinding* Rotate = nullptr;
    std::vector<std::pair<EntityId, EntityId>> Links{};
    std::vector<VerbAdmission> Admissions{};
    std::vector<AuthoredEventDelivery> Heard{};

    static void Deliver(Reaction& self, const AuthoredEventDelivery& delivery)
    {
        self.Heard.push_back(delivery);
        for (const auto& [from, to] : self.Links)
        {
            if (from != delivery.Source)
                continue;
            const AuthoredValue next = AuthoredValue::Entity(to);
            VerbInvocationSource source;
            source.Parent = delivery.Cause.Invocation;
            self.Admissions.push_back(self.Verbs->Invoke(*self.Rotate, { &next, 1 }, source).Status);
        }
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, AChainOfReactionsCompletesInOneDrainWithoutNesting)
{
    VerbRegistry verbs;
    {
        VerbDefinition rotate;
        rotate.Name = "test.rotate";
        DataFieldSchema target;
        target.Key = "target";
        target.Kind = DataFieldKind::Entity;
        rotate.Arguments.Children.push_back(std::move(target));
        VerbRegistrationScope scope(verbs, "test");
        (void)scope.Declare(std::move(rotate));
        ASSERT_TRUE(scope.Commit());
    }
    VerbDispatcher dispatcher(verbs);
    Rotator rotator;
    rotator.Events = &*Events;
    VerbBindingToken token = dispatcher.Bind(verbs.Find("test.rotate"), rotator);

    VerbBindingDesc desc;
    desc.Key = "rotate";
    desc.KeyId = MakeVerbBindingKey(desc.Key);
    desc.VerbName = "test.rotate";
    desc.Inputs = { "which" };
    VerbBindingArgument which;
    which.Key = "target";
    which.Source = VerbArgumentSource::Input;
    which.Text = "which";
    desc.Arguments.push_back(std::move(which));
    std::vector<std::string> errors;
    CompiledVerbBinding rotate;
    ASSERT_TRUE(CompileVerbBinding(desc, VerbBindingEnvironment{ .Verbs = &verbs }, rotate, errors));

    const EntityId a{ .Index = 1, .Generation = 1 };
    const EntityId b{ .Index = 2, .Generation = 1 };
    const EntityId c{ .Index = 3, .Generation = 1 };
    Reaction reaction{ .Verbs = &dispatcher, .Rotate = &rotate, .Links = { { a, b }, { b, c } } };
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Reaction::Deliver>(RotatedEvent, EntityId{}, reaction);

    const AuthoredValue start = AuthoredValue::Entity(a);
    ASSERT_EQ(dispatcher.Invoke(rotate, { &start, 1 }).Status, VerbAdmission::Accepted);
    ASSERT_EQ(rotator.Rotations.size(), 1u);

    const AuthoredEventDrainResult result = Events->Drain(1);
    EXPECT_FALSE(result.BudgetExceeded);
    EXPECT_EQ(result.Remaining, 0u);

    ASSERT_EQ(rotator.Rotations.size(), 3u);
    EXPECT_EQ(rotator.Rotations[1].Target, b);
    EXPECT_EQ(rotator.Rotations[2].Target, c);
    for (const VerbAdmission admission : reaction.Admissions)
        EXPECT_EQ(admission, VerbAdmission::Accepted);

    EXPECT_EQ(rotator.Rotations[1].Parent, rotator.Rotations[0].Id);
    EXPECT_EQ(rotator.Rotations[2].Parent, rotator.Rotations[1].Id);
    ASSERT_EQ(reaction.Heard.size(), 3u);
    EXPECT_EQ(reaction.Heard[1].Root, reaction.Heard[0].Sequence);
    EXPECT_EQ(reaction.Heard[2].Root, reaction.Heard[0].Sequence);
    EXPECT_EQ(reaction.Heard[1].Cause.Event, reaction.Heard[0].Sequence);
    EXPECT_EQ(reaction.Heard[2].Cause.Invocation, rotator.Rotations[2].Id);
}

namespace
{
// Announces the event it reacts to, forever.
struct Echo
{
    AuthoredEventDispatcher* Events = nullptr;
    int Calls = 0;

    static void Deliver(Echo& self, const AuthoredEventDelivery&)
    {
        ++self.Calls;
        (void)self.Events->Announce(EntityId{}, TestPing{ .Count = self.Calls });
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, ARunawayChainIsQuarantinedOnTheSecondExhaustedDrainByDefault)
{
    Events->SetBudget(10);
    Echo echo{ .Events = &*Events };
    AuthoredEventSubscription loop = Events->Subscribe<&Echo::Deliver>(PingEvent, EntityId{}, echo);
    Listener bystander;
    AuthoredEventSubscription other = Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, bystander);

    (void)Events->Announce(EntityId{}, TestPing{});
    const AuthoredEventDrainResult first = Events->Drain(1);
    EXPECT_TRUE(first.BudgetExceeded);
    EXPECT_EQ(first.Remaining, 1u) << "what was left is kept for the next drain";
    EXPECT_EQ(first.QuarantinedRoots, 0u) << "one exhausted drain is a burst, not yet a runaway";
    EXPECT_EQ(Events->LastQuarantine(), nullptr);

    (void)Events->Announce(EntityId{}, TestOther{});
    const AuthoredEventDrainResult second = Events->Drain(2);
    EXPECT_TRUE(second.BudgetExceeded);
    EXPECT_EQ(second.QuarantinedRoots, 1u);
    EXPECT_EQ(second.Remaining, 0u) << "the quarantined chain's occurrences were not discarded";
    EXPECT_EQ(bystander.Heard.size(), 1u) << "other traffic was starved by the runaway chain";

    const AuthoredEventQuarantine* quarantine = Events->LastQuarantine();
    ASSERT_NE(quarantine, nullptr);
    EXPECT_EQ(quarantine->Tick, 2u);
    EXPECT_GE(quarantine->Discarded, 1u);
    ASSERT_FALSE(quarantine->Trace.empty());
    EXPECT_EQ(quarantine->Trace.back().Event, Ping);
    EXPECT_EQ(quarantine->Trace.back().Root, quarantine->Root);

    const int callsBefore = echo.Calls;
    const AuthoredEventDrainResult third = Events->Drain(3);
    EXPECT_EQ(third.Delivered, 0u);
    EXPECT_EQ(echo.Calls, callsBefore);
}

TEST_F(AuthoredEventDispatchTest, ABurstThatDrainsCleanlyNextTimeIsNeverQuarantined)
{
    Events->SetBudget(10);
    Listener listener;
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, listener);
    for (int index = 0; index < 15; ++index)
        (void)Events->Announce(EntityId{}, TestOther{});

    EXPECT_TRUE(Events->Drain(1).BudgetExceeded);
    const AuthoredEventDrainResult second = Events->Drain(2);
    EXPECT_FALSE(second.BudgetExceeded);
    EXPECT_EQ(second.QuarantinedRoots, 0u);
    EXPECT_EQ(listener.Heard.size(), 15u);
    EXPECT_EQ(Events->LastQuarantine(), nullptr);
}

TEST_F(AuthoredEventDispatchTest, AFullQueueRefusesRatherThanDropping)
{
    Events->SetCapacity(2);
    Listener listener;
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, listener);
    EXPECT_EQ(Events->Announce(EntityId{}, TestOther{}).Outcome, Heard);
    EXPECT_EQ(Events->Announce(EntityId{}, TestOther{}).Outcome, Heard);
    EXPECT_EQ(Events->Announce(EntityId{}, TestOther{}).Outcome, Refused);
    EXPECT_EQ(Events->RefusedCount(), 1u);
    EXPECT_EQ(Events->Drain(1).Delivered, 2u);
}

TEST_F(AuthoredEventDispatchTest, AnEventThisCatalogNeverDeclaredIsRefused)
{
    EXPECT_EQ(Events->Announce(EntityId{}, TestUndeclared{}).Outcome, Refused);
    EXPECT_EQ(Events->Queued(), 0u);
    EXPECT_EQ(Events->RefusedCount(), 1u);
}

namespace
{
struct Nester
{
    AuthoredEventDispatcher* Events = nullptr;
    std::size_t NestedDelivered = 99;

    static void Deliver(Nester& self, const AuthoredEventDelivery&)
    {
        self.NestedDelivered = self.Events->Drain(0).Delivered;
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, ADrainFromInsideADeliveryIsRefused)
{
    Nester nester{ .Events = &*Events };
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Nester::Deliver>(OtherEvent, EntityId{}, nester);
    (void)Events->Announce(EntityId{}, TestOther{});
    (void)Events->Announce(EntityId{}, TestOther{});
    EXPECT_EQ(Events->Drain(1).Delivered, 2u);
    EXPECT_EQ(nester.NestedDelivered, 0u);
}

namespace
{
struct Rearranger
{
    AuthoredEventDispatcher* Events = nullptr;
    AuthoredEventHandle Event;
    Listener* Late = nullptr;
    AuthoredEventSubscription* Doomed = nullptr;
    AuthoredEventSubscription LateSubscription{};

    static void Deliver(Rearranger& self, const AuthoredEventDelivery&)
    {
        if (self.Doomed != nullptr)
        {
            self.Doomed->Reset();
            self.Doomed = nullptr;
            self.LateSubscription =
                self.Events->Subscribe<&Listener::Deliver>(self.Event, EntityId{}, *self.Late);
        }
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, ASubscriptionReleasedDuringADeliveryEndsAtOnceAndOneMadeHearsWhatIsAnnouncedNext)
{
    Listener late;
    Listener doomed;
    Rearranger rearranger{ .Events = &*Events, .Event = OtherEvent, .Late = &late };
    AuthoredEventSubscription first =
        Events->Subscribe<&Rearranger::Deliver>(OtherEvent, EntityId{}, rearranger);
    AuthoredEventSubscription doomedSubscription =
        Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, doomed);
    rearranger.Doomed = &doomedSubscription;

    (void)Events->Announce(EntityId{}, TestOther{});
    (void)Events->Announce(EntityId{}, TestOther{});
    (void)Events->Drain(1);

    EXPECT_TRUE(doomed.Heard.empty());
    EXPECT_TRUE(late.Heard.empty()) << "it heard what was announced before it subscribed";

    (void)Events->Announce(EntityId{}, TestOther{});
    (void)Events->Drain(2);
    ASSERT_EQ(late.Heard.size(), 1u);
    EXPECT_EQ(late.Heard.front().Sequence.Value, 3u);
}

namespace
{
// Announces while reading its own payload.
struct Crowder
{
    AuthoredEventDispatcher* Events = nullptr;
    std::vector<std::int64_t> Read{};

    static void Deliver(Crowder& self, const AuthoredEventDelivery& delivery)
    {
        std::int64_t before = -1;
        (void)delivery.Payload->TryGetInt(0, before);
        if (before == 1)
        {
            for (std::int64_t index = 0; index < 8; ++index)
                (void)self.Events->Announce(EntityId{}, TestPing{ .Count = 100 + index });
        }
        std::int64_t after = -1;
        (void)delivery.Payload->TryGetInt(0, after);
        self.Read.push_back(after == before ? after : -1);
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, APayloadStaysValidWhileItsSubscriberAnnounces)
{
    Events->SetCapacity(16);
    Crowder crowder{ .Events = &*Events };
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Crowder::Deliver>(PingEvent, EntityId{}, crowder);
    (void)Events->Announce(EntityId{}, TestPing{ .Count = 1 });
    (void)Events->Drain(1);
    ASSERT_EQ(crowder.Read.size(), 9u);
    EXPECT_EQ(crowder.Read.front(), 1);
    EXPECT_EQ(crowder.Read.back(), 107);
}

TEST_F(AuthoredEventDispatchTest, ASubscriptionOutlivingItsDispatcherIsInert)
{
    Listener listener;
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, listener);
    Events.reset();
    EXPECT_FALSE(subscription.IsValid());
    subscription.Reset();
    SUCCEED();
}

TEST_F(AuthoredEventDispatchTest, AClosedDispatcherRefusesAnnouncements)
{
    Events->CloseAdmission();
    EXPECT_EQ(Events->Announce(EntityId{}, TestOther{}).Outcome, Refused);
}

TEST_F(AuthoredEventDispatchTest, AWarmedAnnounceAndDrainAllocateNothing)
{
    Listener listener;
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, listener);
    listener.Heard.reserve(20000);
    for (std::size_t round = 0; round < 2; ++round)
    {
        for (std::size_t index = 0; index < Events->Capacity(); ++index)
            (void)Events->Announce(EntityId{}, TestPing{ .Count = 1 });
        (void)Events->Drain(round);
    }
    listener.Heard.clear();

    constexpr int kRounds = 100;
    constexpr int kPerRound = 100;
    const std::size_t before = AllocationCount();
    const auto start = std::chrono::steady_clock::now();
    for (int round = 0; round < kRounds; ++round)
    {
        for (int index = 0; index < kPerRound; ++index)
            (void)Events->Announce(EntityId{}, TestPing{ .Count = index });
        (void)Events->Drain(static_cast<std::uint64_t>(round));
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_EQ(AllocationCount(), before) << "a warmed scalar announcement and drain allocated";
    EXPECT_EQ(listener.Heard.size(), static_cast<std::size_t>(kRounds * kPerRound));
    std::printf("authored events: %.1f ns per announced and delivered occurrence (this build)\n",
                std::chrono::duration<double, std::nano>(elapsed).count() / (kRounds * kPerRound));
}

namespace
{
struct Countdown
{
    AuthoredEventDispatcher* Events = nullptr;
    int Heard = 0;

    static void Deliver(Countdown& self, const AuthoredEventDelivery& delivery)
    {
        ++self.Heard;
        std::int64_t count = 0;
        (void)delivery.Payload->TryGetInt(0, count);
        if (count > 0)
            (void)self.Events->Announce(EntityId{}, TestPing{ .Count = count - 1 });
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, TheCutoffIsForSustainedWorkAndItsThresholdIsConfigurable)
{
    Events->SetBudget(10);
    Countdown chain{ .Events = &*Events };
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Countdown::Deliver>(PingEvent, EntityId{}, chain);

    // 26 occurrences: finite, but more than two budgets' worth.
    (void)Events->Announce(EntityId{}, TestPing{ .Count = 25 });
    (void)Events->Drain(1);
    EXPECT_EQ(Events->Drain(2).QuarantinedRoots, 1u);
    EXPECT_EQ(chain.Heard, 20);

    Events->SetQuarantineAfter(3);
    chain.Heard = 0;
    (void)Events->Announce(EntityId{}, TestPing{ .Count = 25 });
    (void)Events->Drain(3);
    (void)Events->Drain(4);
    const AuthoredEventDrainResult last = Events->Drain(5);
    EXPECT_FALSE(last.BudgetExceeded);
    EXPECT_EQ(last.QuarantinedRoots, 0u);
    EXPECT_EQ(chain.Heard, 26);
}

namespace
{
struct Echoer
{
    AuthoredEventDispatcher* Events = nullptr;
    int Accepted = 0;

    static void Deliver(Echoer& self, const AuthoredEventDelivery&)
    {
        if (self.Events->Announce(EntityId{}, TestOther{}).Outcome == AuthoredAnnounceOutcome::Heard)
            ++self.Accepted;
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, AReactionIsQueuedEvenWhenTheQueueStartedFull)
{
    Events->SetCapacity(2);
    Echoer echoer{ .Events = &*Events };
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Echoer::Deliver>(PingEvent, EntityId{}, echoer);
    Listener after;
    AuthoredEventSubscription others =
        Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, after);

    ASSERT_EQ(Events->Announce(EntityId{}, TestPing{}).Outcome, Heard);
    ASSERT_EQ(Events->Announce(EntityId{}, TestPing{}).Outcome, Heard);
    ASSERT_EQ(Events->Announce(EntityId{}, TestPing{}).Outcome, Refused) << "the queue holds two waiting";
    const std::uint64_t refusedBefore = Events->RefusedCount();

    EXPECT_EQ(Events->Drain(1).Delivered, 4u);
    EXPECT_EQ(echoer.Accepted, 2);
    EXPECT_EQ(after.Heard.size(), 2u);
    EXPECT_EQ(Events->RefusedCount(), refusedBefore);
}

// Hand-written encoders that can produce payloads a declaration refuses.
struct TestMood
{
    std::string Choice;
};
template<>
struct AuthoredApiDefinition<TestMood>
{
    static constexpr std::string_view EventName = "test.mood";
    static void Encode(const TestMood& event, AuthoredArguments& payload)
    {
        payload.Resize(1);
        payload.Set(0, AuthoredValue::Enum(event.Choice));
    }
};

struct TestRatio
{
    double Value = 0.0;
};
template<>
struct AuthoredApiDefinition<TestRatio>
{
    static constexpr std::string_view EventName = "test.ratio";
    static void Encode(const TestRatio& event, AuthoredArguments& payload)
    {
        payload.Resize(1);
        payload.Set(0, AuthoredValue::Float(event.Value));
    }
};

TEST_F(AuthoredEventDispatchTest, APayloadTheDeclarationDoesNotAllowIsRefusedWhenAnnounced)
{
    {
        AuthoredEventDefinition mood;
        mood.Name = "test.mood";
        DataFieldSchema choice;
        choice.Key = "choice";
        choice.Kind = DataFieldKind::Enum;
        choice.EnumChoices = { DataEnumChoice{ .Value = "calm", .DisplayName = {}, .Description = {} } };
        mood.Payload.Children.push_back(std::move(choice));
        AuthoredEventDefinition ratio;
        ratio.Name = "test.ratio";
        DataFieldSchema value;
        value.Key = "value";
        value.Kind = DataFieldKind::Float;
        ratio.Payload.Children.push_back(std::move(value));
        AuthoredEventRegistrationScope scope(Registry, "test");
        (void)scope.Declare(std::move(mood));
        (void)scope.Declare(std::move(ratio));
        ASSERT_TRUE(scope.Commit());
    }
    Listener listener;
    AuthoredEventSubscription moods =
        Events->Subscribe<&Listener::Deliver>(Registry.Resolve("test.mood"), EntityId{}, listener);
    AuthoredEventSubscription ratios =
        Events->Subscribe<&Listener::Deliver>(Registry.Resolve("test.ratio"), EntityId{}, listener);

    EXPECT_EQ(Events->Announce(EntityId{}, TestMood{ .Choice = "sulky" }).Outcome, Refused);
    EXPECT_EQ(Events->Announce(EntityId{}, TestRatio{ .Value = std::numeric_limits<double>::quiet_NaN() }).Outcome, Refused);
    EXPECT_EQ(Events->Queued(), 0u);
    EXPECT_EQ(Events->RefusedCount(), 2u);

    EXPECT_EQ(Events->Announce(EntityId{}, TestMood{ .Choice = "calm" }).Outcome, Heard);
    EXPECT_EQ(Events->Announce(EntityId{}, TestRatio{ .Value = 0.5 }).Outcome, Heard);
    EXPECT_EQ(Events->Queued(), 2u);
}

TEST_F(AuthoredEventDispatchTest, ASubscriberHearsOnlyTheContractItResolved)
{
    Listener old;
    AuthoredEventSubscription oldSubscription =
        Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, old);

    {
        AuthoredEventDefinition ping;
        ping.Name = "test.ping";
        DataFieldSchema count;
        count.Key = "count";
        count.Kind = DataFieldKind::Int;
        count.Numeric.Maximum = 100.0;
        ping.Payload.Children.push_back(std::move(count));
        AuthoredEventRegistrationScope scope(Registry, "test");
        (void)scope.Declare(std::move(ping));
        ASSERT_TRUE(scope.Commit());
    }
    ASSERT_FALSE(Registry.IsCurrent(PingEvent));

    Listener stale;
    EXPECT_FALSE(Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, stale).IsValid());
    Listener current;
    AuthoredEventSubscription currentSubscription =
        Events->Subscribe<&Listener::Deliver>(Registry.Resolve("test.ping"), EntityId{}, current);

    (void)Events->Announce(EntityId{}, TestPing{ .Count = 5 });
    (void)Events->Drain(1);
    EXPECT_TRUE(old.Heard.empty()) << "a subscriber was handed a payload layout it was not written for";
    EXPECT_EQ(current.Heard.size(), 1u);
}

TEST_F(AuthoredEventDispatchTest, AHandleFromAnotherCatalogSubscribesNothing)
{
    AuthoredEventRegistry elsewhere;
    AuthoredEventRegistrationScope scope(elsewhere, "elsewhere");
    (void)scope.Declare(Event("elsewhere.first"));
    (void)scope.Declare(Event("elsewhere.second"));
    ASSERT_TRUE(scope.Commit());
    const AuthoredEventHandle foreign = elsewhere.Resolve("elsewhere.second");
    ASSERT_EQ(foreign.Slot, PingEvent.Slot);

    Listener listener;
    EXPECT_FALSE(Events->Subscribe<&Listener::Deliver>(foreign, EntityId{}, listener).IsValid());
}

TEST_F(AuthoredEventDispatchTest, ReleasingManySubscriptionsKeepsTheRestInOrder)
{
    std::vector<int> order;
    std::vector<Listener> listeners(200);
    std::vector<AuthoredEventSubscription> subscriptions;
    for (int index = 0; index < 200; ++index)
    {
        listeners[static_cast<std::size_t>(index)].Tag = index;
        listeners[static_cast<std::size_t>(index)].Order = &order;
        subscriptions.push_back(Events->Subscribe<&Listener::Deliver>(
            OtherEvent, EntityId{}, listeners[static_cast<std::size_t>(index)]));
    }
    for (std::size_t index = 0; index < subscriptions.size(); index += 2)
        subscriptions[index].Reset();
    EXPECT_EQ(Events->SubscriptionCount(), 100u);

    (void)Events->Announce(EntityId{}, TestOther{});
    (void)Events->Drain(1);
    ASSERT_EQ(order.size(), 100u);
    for (std::size_t index = 0; index < order.size(); ++index)
        EXPECT_EQ(order[index], static_cast<int>(index * 2 + 1));
}

namespace
{
struct Thrower
{
    bool Throw = true;
    int Heard = 0;

    static void Deliver(Thrower& self, const AuthoredEventDelivery&)
    {
        ++self.Heard;
        if (self.Throw)
            throw std::runtime_error("the subscriber failed");
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, ASubscriberThatThrowsLeavesTheDispatcherUsable)
{
    Thrower thrower;
    AuthoredEventSubscription subscription =
        Events->Subscribe<&Thrower::Deliver>(OtherEvent, EntityId{}, thrower);
    (void)Events->Announce(EntityId{}, TestOther{});

    EXPECT_THROW((void)Events->Drain(1), std::runtime_error);
    EXPECT_FALSE(Events->IsDraining());

    thrower.Throw = false;
    EXPECT_EQ(Events->Drain(2).Delivered, 1u);
    EXPECT_EQ(thrower.Heard, 2);
}

TEST_F(AuthoredEventDispatchTest, WhatNobodyListensForIsNeitherEncodedNorQueued)
{
    const EntityId a{ .Index = 1, .Generation = 1 };
    const EntityId b{ .Index = 2, .Generation = 1 };
    Listener listener;
    AuthoredEventSubscription elsewhere = Events->Subscribe<&Listener::Deliver>(PingEvent, a, listener);
    EXPECT_EQ(Events->Announce(b, TestPing{}).Outcome, Unheard);
    EXPECT_EQ(Events->Announce(a, TestOther{}).Outcome, Unheard);
    EXPECT_EQ(Events->Queued(), 0u);
    EXPECT_EQ(Events->EncodedCount(), 0u);
    EXPECT_EQ(Events->RefusedCount(), 0u);

    EXPECT_EQ(Events->Announce(a, TestPing{}).Outcome, Heard);
    EXPECT_EQ(Events->EncodedCount(), 1u);
}

TEST_F(AuthoredEventDispatchTest, SubscribersToOneEntityAndToAnyHearInTheOrderTheySubscribed)
{
    const EntityId a{ .Index = 1, .Generation = 1 };
    std::vector<int> order;
    std::vector<Listener> listeners{ { 1, &order }, { 2, &order }, { 3, &order }, { 4, &order } };
    std::vector<AuthoredEventSubscription> subscriptions;
    for (std::size_t index = 0; index < listeners.size(); ++index)
        subscriptions.push_back(Events->Subscribe<&Listener::Deliver>(
            OtherEvent, index % 2 == 0 ? a : EntityId{}, listeners[index]));
    (void)Events->Announce(a, TestOther{});
    (void)Events->Drain(1);
    EXPECT_EQ(order, (std::vector<int>{ 1, 2, 3, 4 }));
}

TEST_F(AuthoredEventDispatchTest, OneHappeningAtTwoEntitiesIsHeardAtEachAndOnceByWhoHearsAnywhere)
{
    const EntityId a{ .Index = 1, .Generation = 1 };
    const EntityId b{ .Index = 2, .Generation = 1 };
    Listener atB;
    Listener anywhere;
    AuthoredEventSubscription first = Events->Subscribe<&Listener::Deliver>(OtherEvent, b, atB);
    AuthoredEventSubscription second = Events->Subscribe<&Listener::Deliver>(OtherEvent, EntityId{}, anywhere);

    const EntityId ends[] = { EntityId{}, a, b };
    EXPECT_EQ(Events->AnnounceAtEach(ends, TestOther{}).Outcome, Heard);
    (void)Events->Drain(1);
    EXPECT_EQ(atB.Heard.size(), 1u);
    ASSERT_EQ(anywhere.Heard.size(), 1u);
    EXPECT_EQ(anywhere.Heard.front().Source, a);

    const EntityId nowhere[] = { EntityId{}, EntityId{} };
    EXPECT_EQ(Events->AnnounceAtEach(nowhere, TestOther{}).Outcome, Unheard);
}

namespace
{
// Keeps what it is offered, as a response waiting to run does.
struct Keeper
{
    std::vector<HeldOccurrence> Kept;
    bool Keeps = true;
    int Offered = 0;

    void Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt)
    {
        ++Offered;
        if (!Keeps)
            return;
        Kept.push_back(announcement.Hold());
        ++receipt.Admitted;
    }
};

struct SaysHowReady
{
    AuthoredEventReadiness Says = AuthoredEventReadiness::Unanswered;
    int Asked = 0;
    bool HeardAnywhere = true;

    void Take(AuthoredAnnouncement&, AuthoredEventReceipt&) {}
    void Judge(AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer)
    {
        ++Asked;
        HeardAnywhere = announcement.At().HeardAnywhere;
        answer.Readiness = std::max(answer.Readiness, Says);
    }
};
} // namespace

TEST_F(AuthoredEventDispatchTest, AReceiverIsOfferedEachAnnouncementAtOnceAndSharesOneEncoding)
{
    Keeper first;
    Keeper second;
    Listener listener;
    AuthoredEventReceiverToken a = Events->Receive<&Keeper::Take>(first);
    AuthoredEventReceiverToken b = Events->Receive<&Keeper::Take>(second);
    AuthoredEventSubscription subscription = Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, listener);

    const AuthoredEventReceipt receipt = Events->Announce(EntityId{}, TestPing{ .Count = 5 }, { .HappenedAt = 7 });
    EXPECT_EQ(receipt.Outcome, Heard);
    EXPECT_EQ(receipt.Admitted, 2u);
    EXPECT_EQ(Events->EncodedCount(), 1u);
    EXPECT_EQ(Events->OccurrencesHeld(), 1u);
    ASSERT_EQ(first.Kept.size(), 1u);
    EXPECT_EQ(first.Kept[0]->HappenedAt, 7u);

    (void)Events->Drain(1);
    second.Kept.clear();
    std::int64_t count = 0;
    EXPECT_TRUE(first.Kept[0]->Payload.TryGetInt(0, count)) << "a drain ended what a receiver still keeps";
    EXPECT_EQ(count, 5);
    first.Kept.clear();
    EXPECT_EQ(Events->OccurrencesHeld(), 0u);

    first.Keeps = false;
    b.Reset();
    EXPECT_EQ(Events->Announce(EntityId{}, TestOther{}).Outcome, Unheard);
    EXPECT_EQ(first.Offered, 2);
    EXPECT_EQ(second.Offered, 1) << "a released receiver was offered another";
}

TEST_F(AuthoredEventDispatchTest, WhatTheQueueHasNoRoomForIsOfferedToNoReceiver)
{
    Events->SetCapacity(1);
    Keeper keeper;
    Listener listener;
    AuthoredEventReceiverToken receiving = Events->Receive<&Keeper::Take>(keeper);
    AuthoredEventSubscription subscription = Events->Subscribe<&Listener::Deliver>(PingEvent, EntityId{}, listener);
    EXPECT_EQ(Events->Announce(EntityId{}, TestPing{}).Admitted, 1u);
    const AuthoredEventReceipt full = Events->Announce(EntityId{}, TestPing{});
    EXPECT_EQ(full.Outcome, Refused);
    EXPECT_EQ(full.Admitted, 0u);
    EXPECT_EQ(keeper.Offered, 1) << "answered, and announced again it would be answered twice";
    keeper.Kept.clear();
}

TEST_F(AuthoredEventDispatchTest, AskingWhoWouldAnswerTellsNobodyAndStopsAtOneThatWould)
{
    Keeper keeper;
    AuthoredEventReceiverToken receiving = Events->Receive<&Keeper::Take>(keeper);
    EXPECT_EQ(Events->Availability(EntityId{}, TestPing{ .Count = 3 }).Readiness, AuthoredEventReadiness::Unanswered)
        << "it says nothing of what it would answer";

    SaysHowReady shut{ .Says = AuthoredEventReadiness::Blocked };
    SaysHowReady open{ .Says = AuthoredEventReadiness::Available };
    SaysHowReady last{ .Says = AuthoredEventReadiness::Blocked };
    const std::array judging{ Events->Receive<&SaysHowReady::Take, &SaysHowReady::Judge>(shut),
                              Events->Receive<&SaysHowReady::Take, &SaysHowReady::Judge>(open),
                              Events->Receive<&SaysHowReady::Take, &SaysHowReady::Judge>(last) };
    const AuthoredEventAvailability answer = Events->Availability(EntityId{}, TestPing{ .Count = 3 });
    EXPECT_EQ(answer.Readiness, AuthoredEventReadiness::Available);
    EXPECT_TRUE(answer.RuntimeStateKnown);
    EXPECT_EQ(shut.Asked + open.Asked, 2);
    EXPECT_EQ(last.Asked, 0);
    EXPECT_FALSE(open.HeardAnywhere) << "whoever listens anywhere says nothing of this place";
    EXPECT_EQ(keeper.Offered, 0);
    EXPECT_EQ(Events->Queued(), 0u);
    EXPECT_EQ(Events->OccurrencesHeld(), 0u);
}
