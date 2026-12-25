#include "UseHarness.h"

#include "../support/LinkedZonesFixture.h"

#include <controller/AimOrigin.h>

namespace
{
struct TerminalAndSwitch
{
    static constexpr float kSwitchYaw = 0.5f;
    EntityId Terminal;
    EntityId Switch;

    explicit TerminalAndSwitch(UseHarness& harness)
    {
        Terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1));
        Switch = harness.Usable(harness.Ahead(kSwitchYaw, 2.0f), UseBinding(2));
        harness.Step(); // the colliders become bodies
    }
};
} // namespace

TEST(InteractUse, LookingAtOneOfTwoUsableThingsUsesOnlyThatOne)
{
    UseHarness harness;
    const TerminalAndSwitch scene(harness);

    EXPECT_EQ(harness.Candidate().Target, scene.Terminal);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));

    harness.Look(TerminalAndSwitch::kSwitchYaw);
    EXPECT_EQ(harness.Candidate().Target, scene.Switch);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1, 2 }));
    ASSERT_EQ(harness.Marks.size(), 2u);
    EXPECT_EQ(harness.Marks[1].Instigator, harness.Pawn) << "the user is the occurrence's instigator";
}

TEST(InteractUse, LookingAtNothingFindsNothingAndUsesNothing)
{
    UseHarness harness;
    const TerminalAndSwitch scene(harness);
    harness.Look(3.0f); // away from both

    EXPECT_FALSE(harness.Candidate().Target.IsValid());
    harness.Use();
    EXPECT_TRUE(harness.Marks.empty());
    EXPECT_EQ(harness.Pass->Stats().Offered, 0u);
}

TEST(InteractUse, AWallInFrontOfATerminalIsWhatTheRayStrikes)
{
    UseHarness harness;
    const EntityId terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1));
    (void)harness.Wall(harness.Ahead(0.0f, 1.0f), Vec3d(1.0f, 1.0f, 0.05f));
    harness.Step();

    EXPECT_FALSE(harness.Candidate().Target.IsValid()) << "nothing behind the first body is considered";
    harness.Use();
    EXPECT_TRUE(harness.Marks.empty());
    (void)terminal;
}

TEST(InteractUse, TriggerVolumesNeitherBlockTheRayNorAnswerIt)
{
    UseHarness harness;
    const EntityId terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1));
    (void)harness.Usable(harness.Ahead(0.0f, 1.0f), UseBinding(9), /*trigger*/ true);
    harness.Step();

    EXPECT_EQ(harness.Candidate().Target, terminal);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));
}

TEST(InteractUse, SomethingBeyondTheReachIsNotACandidate)
{
    UseHarness harness;
    (void)harness.Usable(harness.Ahead(0.0f, 4.0f), UseBinding(1));
    harness.Step();

    EXPECT_FALSE(harness.Candidate(2.5f).Target.IsValid());
    harness.Use();
    EXPECT_TRUE(harness.Marks.empty());
}

TEST(InteractUse, FindingACandidateAnnouncesNothing)
{
    UseHarness harness;
    const TerminalAndSwitch scene(harness);
    for (int i = 0; i < 8; ++i)
        EXPECT_EQ(harness.Candidate().Target, scene.Terminal);
    harness.Steps(2);

    const ResponsesSystem::Counters& stats = harness.Pass->Stats();
    EXPECT_EQ(stats.Offered, 0u);
    EXPECT_EQ(stats.Admitted, 0u);
    EXPECT_EQ(harness.Pass->Pending(), 0u);
    EXPECT_TRUE(harness.Marks.empty());
}

TEST(InteractUse, AGraphThatWaitsToBeUsedIsACandidateAndItsUseIsAccepted)
{
    UseHarness harness;
    const EntityId lever = harness.GraphOn(harness.Ahead(0.0f, 2.0f), R"({"states": [
        {"key": "up", "exits": [{"key": "pulled", "on_event": "interact.use", "to": "down"}]},
        {"key": "down", "steps": [{"key": "begin", "on_enter": true, "next": "mark"},
            {"key": "mark", "verb": "test.mark", "arguments": {"value": 4}}]}]})");
    harness.Steps(2);

    EXPECT_EQ(harness.Candidate().Target, lever);
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Available);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 4 }));
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Blocked)
        << "it listens for a use in its other state";
}

TEST(InteractUse, HoldingUseIsOneUse)
{
    UseHarness harness;
    const TerminalAndSwitch scene(harness);

    harness.Step({ Press() });
    harness.Steps(20); // held throughout
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));

    harness.Step({ Release() });
    harness.Step({ Press() });
    harness.Steps(2);
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1, 1 })) << "a second press is a second use";
    (void)scene;
}

TEST(InteractUse, ADisabledBindingIsBlockedAndDoesNotRun)
{
    UseHarness harness;
    const EntityId terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1, R"("enabled": false)"));
    harness.Step();

    const UseCandidate candidate = harness.Candidate();
    EXPECT_EQ(candidate.Target, terminal) << "blocked is still a candidate: a prompt can say so";
    EXPECT_EQ(candidate.Availability.Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_TRUE(candidate.Availability.RuntimeStateKnown);
    harness.Use();
    EXPECT_TRUE(harness.Marks.empty());
}

TEST(InteractUse, AOnceBindingAnswersOnceAndIsBlockedAfter)
{
    UseHarness harness;
    (void)harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1, R"("once": true)"));
    harness.Step();

    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Available);
    harness.Use();
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Blocked);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));
}

TEST(InteractUse, ACoolingBindingIsBlockedUntilItCools)
{
    UseHarness harness;
    (void)harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1, R"("cooldown": 0.5)"));
    harness.Step();

    harness.Use();
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Blocked);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));

    harness.Steps(60);
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Available);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1, 1 }));
}

TEST(InteractUse, AFailedConditionIsBlockedAndDoesNotRun)
{
    UseHarness harness;
    const EntityId terminal = harness.Usable(
        harness.Ahead(0.0f, 2.0f),
        UseBinding(1, {}, R"([{"query": "test.ready", "arguments": {"target": {"port": "activator"}}}])"));
    harness.Step();
    harness.Ready.Unready.insert(harness.Pawn);

    EXPECT_EQ(harness.Candidate().Target, terminal);
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Blocked);
    harness.Use();
    EXPECT_TRUE(harness.Marks.empty());

    harness.Ready.Unready.clear();
    EXPECT_EQ(harness.Candidate().Availability.Readiness, AuthoredEventReadiness::Available);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));
}

TEST(InteractUse, ABindingSwitchedOffAfterAdmissionDoesNotRun)
{
    UseHarness harness;
    const EntityId terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1));
    harness.Step();

    // Availability said yes; the pass still says no.
    harness.Step({ Press() });
    ASSERT_EQ(harness.Pass->Stats().Admitted, 1u);
    harness.Entities().TryGet<Responses>(terminal)->Disabled = 1u;
    harness.Step({ Release() });
    harness.Steps(2);
    EXPECT_TRUE(harness.Marks.empty());
    EXPECT_GE(harness.Pass->Stats().Gated, 1u);
}

TEST(InteractUse, OnlyTheAuthorityUses)
{
    UseHarness harness;
    const TerminalAndSwitch scene(harness);
    harness.BecomeClient();

    harness.Use();
    EXPECT_TRUE(harness.Marks.empty());
    EXPECT_EQ(harness.Pass->Stats().Admitted, 0u);

    AuthoredArguments arguments;
    arguments.Resize(4);
    arguments.Set(0, AuthoredValue::Entity(harness.Pawn));
    arguments.Set(1, AuthoredValue::Float(2.5));
    VerbInvocation invocation;
    invocation.Verb = harness.Verbs->Registry().Find(AuthoredApiDefinition<InteractUseOperations>::Name_Use);
    invocation.Arguments = &arguments;
    InteractUseOperations operations(harness.Entities(), harness.Physics(), *harness.Events);
    EXPECT_EQ(CallGeneratedVerb(operations, AuthoredApiDefinition<InteractUseOperations>::Name_Use, invocation,
                                &harness.Entities())
                  .Status,
              VerbAdmission::NotAuthority);
    (void)scene;
}

TEST(InteractUse, TheVerbSaysWhyItDidNotUse)
{
    UseHarness harness;
    (void)harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1));
    harness.Step();
    InteractUseOperations operations(harness.Entities(), harness.Physics(), *harness.Events);
    const auto use = [&](double range) {
        AuthoredArguments arguments;
        arguments.Resize(4);
        arguments.Set(0, AuthoredValue::Entity(harness.Pawn));
        arguments.Set(1, AuthoredValue::Float(range));
        VerbInvocation invocation;
        invocation.Verb = harness.Verbs->Registry().Find(AuthoredApiDefinition<InteractUseOperations>::Name_Use);
        invocation.Arguments = &arguments;
        return CallGeneratedVerb(operations, AuthoredApiDefinition<InteractUseOperations>::Name_Use, invocation).Status;
    };

    EXPECT_EQ(use(0.0), VerbAdmission::Refused) << "a zero reach is allowed and reaches nothing";
    EXPECT_EQ(use(-1.0), VerbAdmission::InvalidArguments);
    harness.Pass->SetCapacity(1);
    EXPECT_EQ(use(2.5), VerbAdmission::Accepted);
    EXPECT_EQ(use(2.5), VerbAdmission::QueueFull) << "the queue's refusal, not a target's";
}

TEST(InteractUse, AClientDiscoversButNeverConfirms)
{
    UseHarness harness;
    const EntityId terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), UseBinding(1, R"("once": true)"));
    harness.Step();
    harness.Entities().TryGet<Responses>(terminal)->Consumed = 1u;
    harness.BecomeClient();

    const UseCandidate candidate = harness.Candidate();
    EXPECT_EQ(candidate.Target, terminal) << "the authored binding is on the client's copy";
    EXPECT_FALSE(candidate.Availability.RuntimeStateKnown);
    EXPECT_EQ(candidate.Availability.Readiness, AuthoredEventReadiness::Available)
        << "the client cannot see consumption, and must not pretend to: Available here is provisional";
}

TEST(InteractUse, AClientConditionThatFailsIsProvisionalToo)
{
    UseHarness harness;
    (void)harness.Usable(
        harness.Ahead(0.0f, 2.0f),
        UseBinding(1, {}, R"([{"query": "test.ready", "arguments": {"target": {"port": "activator"}}}])"));
    harness.Step();
    harness.Ready.Unready.insert(harness.Pawn);
    harness.BecomeClient();

    const UseCandidate candidate = harness.Candidate();
    EXPECT_EQ(candidate.Availability.Readiness, AuthoredEventReadiness::Blocked);
    EXPECT_FALSE(candidate.Availability.RuntimeStateKnown) << "a client's false is its own reading, not a verdict";
}

TEST(InteractUse, APressUsesTheAimHeldWhenItsTickRunsNotOneLookedUpBefore)
{
    UseHarness harness;
    const TerminalAndSwitch scene(harness);
    EXPECT_EQ(harness.Candidate().Target, scene.Terminal);
    harness.Look(TerminalAndSwitch::kSwitchYaw);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 2 }));
}

TEST(InteractUse, AResponseThatUsesSomethingElseRunsToItsEndAndTheOtherAnswersNextPass)
{
    UseHarness harness;
    const Vec3d switchAt = harness.Ahead(TerminalAndSwitch::kSwitchYaw, 2.0f);
    const Aim eyes = AimOf(harness.Entities(), harness.Pawn);
    const Vec3d toSwitch = (switchAt - eyes.Origin).Normalized();
    // Judging the switch happens between the terminal's commands; it must not share the run's ports.
    const std::string terminalBindings = std::format(
        R"({{"use": {{"on": "interact.use", "sequence": {{"commands": [
            {{"verb": "interact.use", "arguments": {{"activator": {{"port": "activator"}}, "range": {{"const": 5}},
                "origin": {{"const": [{}, {}, {}]}}, "direction": {{"const": [{}, {}, {}]}}}}}},
            {{"verb": "test.mark", "arguments": {{"value": {{"const": 1}}, "who": {{"port": "self"}}}}}}]}}}}}})",
        eyes.Origin.X, eyes.Origin.Y, eyes.Origin.Z, toSwitch.X, toSwitch.Y, toSwitch.Z);
    const EntityId terminal = harness.Usable(harness.Ahead(0.0f, 2.0f), terminalBindings);
    (void)harness.Usable(switchAt,
                         UseBinding(2, {}, R"([{"query": "test.ready", "arguments": {"target": {"port": "activator"}}}])"));
    harness.Step();

    harness.Step({ Press() });
    EXPECT_TRUE(harness.Marks.empty());
    harness.Step({ Release() }); // the terminal's pass: its use admits the switch's, then it marks
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));
    ASSERT_EQ(harness.Marks.size(), 1u);
    EXPECT_EQ(harness.Marks[0].Who, terminal) << "the terminal's run read its own ports after the nested judgement";
    harness.Step(); // the switch's pass
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1, 2 }));
    ASSERT_EQ(harness.Marks.size(), 2u);
    EXPECT_EQ(harness.Marks[1].Instigator, harness.Pawn) << "the nested use is still the user's";
    EXPECT_EQ(harness.Pass->Stats().Failed, 0u);
}

TEST(InteractUse, ASequenceFirstCompiledByALookupStillReportsItsDiagnostics)
{
    UseHarness harness;
    (void)harness.Usable(harness.Ahead(0.0f, 2.0f),
                         R"({"use": {"on": "interact.use", "sequence": {"commands": [{"verb": "test.undeclared"}]}}})");
    (void)harness.Usable(harness.Ahead(TerminalAndSwitch::kSwitchYaw, 2.0f), UseBinding(2));
    harness.Step();

    (void)harness.Candidate(); // compiles the broken sequence
    harness.Look(TerminalAndSwitch::kSwitchYaw);
    harness.Use(); // the pass runs the other one
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 2 }));
    std::string logged;
    for (const CapturedLog::Line& line : harness.Logged.Lines)
        logged += "\n  " + line.Message;
    EXPECT_GE(harness.Logged.Count("test.undeclared"), 1u)
        << "the broken sequence's diagnostics were never reported; logged:" << logged;
}

TEST(InteractUse, TheVerbAndTheOccurrenceShareANameInSeparateCatalogs)
{
    UseHarness harness;
    const VerbRegistry& verbs = harness.Verbs->Registry();
    const AuthoredEventRegistry* events = FindAuthoredEventRegistry(std::as_const(harness.Entities()));
    ASSERT_NE(events, nullptr);
    ASSERT_TRUE(verbs.Find(AuthoredApiDefinition<InteractUseOperations>::Name_Use).IsValid());
    ASSERT_TRUE(events->Find(kAuthoredEventName<InteractUse>).IsValid());
    EXPECT_EQ(verbs.Get(verbs.Find(AuthoredApiDefinition<InteractUseOperations>::Name_Use))->Arguments.Children.size(), 4u);
    EXPECT_EQ(events->Get(events->Find(kAuthoredEventName<InteractUse>))->Instigator, "activator");
}

TEST(InteractUse, TwoGamesConfigureTheirOwnActionAndReach)
{
    UseHarness shortReach({ .Action = "use", .Range = 2.5, .Direction = {} });
    UseHarness longReach({ .Action = "interact.primary", .Range = 6.0, .Direction = {} });
    for (UseHarness* game : { &shortReach, &longReach })
    {
        (void)game->Usable(game->Ahead(0.0f, 4.0f), UseBinding(1));
        game->Step();
        game->Use();
    }
    EXPECT_TRUE(shortReach.Marks.empty()) << "four metres is beyond a 2.5 m reach";
    EXPECT_EQ(longReach.Values(), (std::vector<double>{ 1 }));

    const InputActionRegistry& actions = longReach.Actions;
    EXPECT_TRUE(actions.Find("interact.primary").IsValid());
    EXPECT_FALSE(actions.Find("use").IsValid()) << "the second game has no action named use at all";
}

TEST(InteractUse, AGameMayCastAlongItsOwnDirectionInsteadOfTheAim)
{
    UseHarness facing({ .Action = "use", .Range = 3.0, .Direction = "[0, -1, 0]" });
    const EntityId below = facing.Usable(Vec3d(0.0f, kEyeHeight - 1.0f, 0.0f), UseBinding(7));
    (void)facing.Usable(facing.Ahead(0.0f, 2.0f), UseBinding(1));
    facing.Step();

    facing.Use();
    EXPECT_EQ(facing.Values(), (std::vector<double>{ 7 }));
    (void)below;
}

namespace
{
    constexpr LinkId kDoorAhead{ 0xe1 };
    constexpr float kMetresToTheDoor = 1.0f;
    constexpr float kFarDoorX = 40.0f;
    constexpr float kTerminalX = 39.0f;
    // What UseHarness::Usable makes.
    constexpr float kHalfATerminal = 0.2f;
    constexpr float kFarDoorToTheTerminal = kFarDoorX - (kTerminalX + kHalfATerminal);

    // A door a metre ahead of the pawn, facing it, that leads out of one 40 m off facing -X, with a terminal in
    // front of that.
    EntityId TerminalThroughADoorAhead(UseHarness& harness, std::uint32_t directions)
    {
        using namespace linked_zones;
        constexpr ZoneId room{ 1 };
        constexpr ZoneId hall{ 2 };
        constexpr PersistentEntityId near{ 0xa1 };
        constexpr PersistentEntityId far{ 0xa2 };
        ImportPlayedZone(harness.Runtime, harness.Schema, room,
                         ZoneWith({ { near, At(harness.Ahead(0.0f, kMetresToTheDoor), 180.0f) } }));
        ImportPlayedZone(harness.Runtime, harness.Schema, hall,
                         ZoneWith({ { far, At(Vec3d(kFarDoorX, kEyeHeight, 0.0f), 90.0f) } }));
        AuthorLinks(harness.Runtime, harness.Schema, { Link(kDoorAhead, room, near, hall, far, directions) });
        World& world = harness.Entities();
        if (!world.HasResource<ResolvedLinks>())
            world.AddResource<ResolvedLinks>();
        world.GetResource<ResolvedLinks>().Update(harness.Runtime);
        const EntityId terminal = harness.Usable(Vec3d(kTerminalX, kEyeHeight, 0.0f), UseBinding(1));
        harness.Step();
        return terminal;
    }
}

TEST(InteractUse, TheAimReachesThroughOneLink)
{
    UseHarness harness;
    const EntityId terminal = TerminalThroughADoorAhead(harness, DockDirectionBoth);

    const UseCandidate candidate = harness.Candidate();
    EXPECT_EQ(candidate.Target, terminal);
    EXPECT_NEAR(candidate.Distance, 1.8f, 1e-3f) << "counted along the whole way";
    EXPECT_NEAR(candidate.Point.X, 39.2f, 1e-3f) << "where it stands";
    ASSERT_TRUE(candidate.Through.has_value());
    EXPECT_EQ(candidate.Through->Id, kDoorAhead);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));

    EXPECT_FALSE(harness.Candidate(1.5f).Target.IsValid()) << "out of reach by the way through the link";
}

TEST(InteractUse, TheAimDoesNotReachThroughAnEndThatLetsNobodyIn)
{
    UseHarness harness;
    (void)TerminalThroughADoorAhead(harness, DockDirectionBToA);
    EXPECT_FALSE(harness.Candidate().Target.IsValid());
}

// A step from walking in, their eye is through the door and the rest of them is not.
TEST(InteractUse, AnEyePastTheDoorUsesWhatIsBehindIt)
{
    UseHarness harness;
    const EntityId terminal = TerminalThroughADoorAhead(harness, DockDirectionBoth);
    constexpr float kEyePastTheDoor = 0.3f;
    harness.Entities().AddComponent<AimOrigin>(harness.Pawn,
                                               AimOrigin{ Vec3d::Forward() * (kMetresToTheDoor + kEyePastTheDoor) });

    const UseCandidate candidate = harness.Candidate();
    EXPECT_EQ(candidate.Target, terminal);
    EXPECT_NEAR(candidate.Distance, kFarDoorToTheTerminal - kEyePastTheDoor, 1e-3f);
    EXPECT_NEAR(candidate.Point.X, kTerminalX + kHalfATerminal, 1e-3f);
    ASSERT_TRUE(candidate.Through.has_value()) << "what was found is not in the room they stand in";
    EXPECT_EQ(candidate.Through->Id, kDoorAhead);
    harness.Use();
    EXPECT_EQ(harness.Values(), (std::vector<double>{ 1 }));
}
