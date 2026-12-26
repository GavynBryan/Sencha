// What a verb's kind and classification add to dispatch: a lease is acquired for an
// owner and released by it, an instant verb is never held, a cosmetic producer
// cannot reach a gameplay operation, only a lease that completes is asked how it
// stands, a hold whose owner has ended is released, and one that updates is updated
// where a presenter would take it again.

#include <authored/PresentedHolds.h>
#include <authored/VerbBindingCompiler.h>
#include <authored/VerbDispatcher.h>
#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <functional>
#include <string>
#include <vector>

namespace
{
struct Declared
{
    std::string Name;
    VerbKind Kind = VerbKind::Instant;
    AuthoredScope Scope = AuthoredScope::Gameplay;
    AuthoredPrediction Prediction = AuthoredPrediction::AuthorityOnly;
    bool Completes = false;
    bool Updates = false;
};

bool Declare(VerbRegistry& registry, const Declared& declared)
{
    VerbDefinition definition;
    definition.Name = declared.Name;
    definition.Kind = declared.Kind;
    definition.Scope = declared.Scope;
    definition.Prediction = declared.Prediction;
    definition.Completes = declared.Completes;
    definition.Updates = declared.Updates;
    VerbRegistrationScope scope(registry, "test");
    (void)scope.Declare(std::move(definition));
    return scope.Commit();
}

// Records every call, which is what a lease provider's two halves look like from
// outside: an acquire with arguments, a release with only the owner.
class RecordingOperation
{
public:
    VerbAnswer Invoke(const VerbInvocation& invocation)
    {
        Calls.push_back({ invocation.Step, invocation.Owner, invocation.Tick, invocation.Arguments != nullptr,
                          invocation.GravityFrame != nullptr });
        if (Reenter != nullptr)
            ReentrantStatus = Reenter->ReleaseLease(invocation.Verb, invocation.Owner);
        if (invocation.Step == LeaseStep::Probe)
            return VerbAnswerOf(Standing);
        return VerbAdmission::Accepted;
    }

    struct Call
    {
        LeaseStep Step = LeaseStep::None;
        LeaseOwner Owner;
        std::uint64_t Tick = 0;
        bool HadArguments = false;
        bool HadGravityFrame = false;
    };

    std::vector<Call> Calls;
    VerbDispatcher* Reenter = nullptr;
    VerbAdmission ReentrantStatus = VerbAdmission::Accepted;
    LeaseStanding Standing = LeaseStanding::Held;
};

class VerbLeaseTest : public ::testing::Test
{
protected:
    CompiledVerbBinding Compile(std::string_view verb)
    {
        VerbBindingDesc desc;
        desc.Key = std::string(verb) + ".binding";
        desc.KeyId = MakeVerbBindingKey(desc.Key);
        desc.VerbName = std::string(verb);
        CompiledVerbBinding compiled;
        std::vector<std::string> errors;
        EXPECT_TRUE(CompileVerbBinding(desc, VerbBindingEnvironment{ .Verbs = &Verbs }, compiled, errors));
        return compiled;
    }

    VerbRegistry Verbs;
    const LeaseOwner Holder{ .Entity = EntityId{ 4, 1 }, .Key = 77 };
};
}

TEST_F(VerbLeaseTest, ALeaseIsAcquiredForItsOwnerAndReleasedByIt)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    VerbDispatcher dispatcher(Verbs);
    VerbTraceRing trace(8);
    dispatcher.SetTrace(&trace);
    RecordingOperation operation;
    const VerbId hold = Verbs.Find("test.hold");
    const VerbBindingToken token = dispatcher.Bind(hold, operation);

    const CompiledVerbBinding binding = Compile("test.hold");
    EXPECT_TRUE(dispatcher.AcquireLease(binding, {}, Holder).Accepted());
    EXPECT_EQ(dispatcher.ReleaseLease(hold, Holder), VerbAdmission::Accepted);

    ASSERT_EQ(operation.Calls.size(), 2u);
    EXPECT_EQ(operation.Calls[0].Step, LeaseStep::Acquire);
    EXPECT_EQ(operation.Calls[0].Owner, Holder);
    EXPECT_TRUE(operation.Calls[0].HadArguments);
    EXPECT_EQ(operation.Calls[1].Step, LeaseStep::Release);
    EXPECT_EQ(operation.Calls[1].Owner, Holder);
    EXPECT_FALSE(operation.Calls[1].HadArguments) << "a release names only its owner";
    const std::vector<VerbTraceRecord> records = trace.Snapshot();
    ASSERT_EQ(records.size(), 2u);
    EXPECT_EQ(records[1].Event, VerbTraceEvent::Released);
}

TEST_F(VerbLeaseTest, KindsAreNotInterchangeable)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.once" }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation operation;
    const VerbBindingToken holdToken = dispatcher.Bind(Verbs.Find("test.hold"), operation);
    const VerbBindingToken onceToken = dispatcher.Bind(Verbs.Find("test.once"), operation);

    EXPECT_EQ(dispatcher.Invoke(Compile("test.hold"), {}).Status, VerbAdmission::KindMismatch);
    EXPECT_EQ(dispatcher.AcquireLease(Compile("test.once"), {}, Holder).Status, VerbAdmission::KindMismatch);
    EXPECT_EQ(dispatcher.ReleaseLease(Verbs.Find("test.once"), Holder), VerbAdmission::KindMismatch);
    EXPECT_EQ(dispatcher.AcquireLease(Compile("test.hold"), {}, LeaseOwner{}).Status,
              VerbAdmission::InvalidArguments)
        << "a hold nobody owns could never be released";
    EXPECT_TRUE(operation.Calls.empty());
}

TEST_F(VerbLeaseTest, AReleaseFromInsideADispatchIsRefused)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation operation;
    operation.Reenter = &dispatcher;
    const VerbBindingToken token = dispatcher.Bind(Verbs.Find("test.hold"), operation);

    EXPECT_TRUE(dispatcher.AcquireLease(Compile("test.hold"), {}, Holder).Accepted());
    EXPECT_EQ(operation.ReentrantStatus, VerbAdmission::Reentrant);
    EXPECT_EQ(operation.Calls.size(), 1u);
}

TEST_F(VerbLeaseTest, AnUnboundLeaseHasNothingToRelease)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    VerbDispatcher dispatcher(Verbs);
    EXPECT_EQ(dispatcher.ReleaseLease(Verbs.Find("test.hold"), Holder), VerbAdmission::Unavailable);
}

TEST_F(VerbLeaseTest, ScopeMismatchIsRefusedAtRuntime)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.damage" }));
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.sparkle",
                                 .Scope = AuthoredScope::Cosmetic,
                                 .Prediction = AuthoredPrediction::Presentation }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation operation;
    const VerbBindingToken damage = dispatcher.Bind(Verbs.Find("test.damage"), operation);
    const VerbBindingToken sparkle = dispatcher.Bind(Verbs.Find("test.sparkle"), operation);
    const VerbInvocationSource cosmetic{ .Scope = AuthoredScope::Cosmetic };

    EXPECT_EQ(dispatcher.Invoke(Compile("test.damage"), {}, cosmetic).Status, VerbAdmission::ScopeMismatch);
    EXPECT_TRUE(operation.Calls.empty()) << "presentation never reaches a gameplay operation";
    EXPECT_TRUE(dispatcher.Invoke(Compile("test.sparkle"), {}, cosmetic).Accepted());
    EXPECT_TRUE(dispatcher.Invoke(Compile("test.sparkle"), {}).Accepted())
        << "gameplay may ask for presentation";
}

TEST_F(VerbLeaseTest, AClassificationThatContradictsItselfIsRefused)
{
    EXPECT_FALSE(Declare(Verbs, { .Name = "test.predicted_sparkle",
                                  .Scope = AuthoredScope::Cosmetic,
                                  .Prediction = AuthoredPrediction::Simulation }));
    EXPECT_FALSE(Declare(Verbs, { .Name = "test.presented_damage", .Prediction = AuthoredPrediction::Presentation }));
    EXPECT_EQ(Verbs.InstallationErrors().size(), 2u);
    EXPECT_FALSE(Verbs.Find("test.predicted_sparkle").IsValid());
}

TEST_F(VerbLeaseTest, KindAndClassificationArePartOfTheContract)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    const VerbId hold = Verbs.Find("test.hold");
    const VerbContractRevision before = Verbs.Revision(hold);
    const CompiledVerbBinding stale = Compile("test.hold");

    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold",
                                 .Kind = VerbKind::Lease,
                                 .Prediction = AuthoredPrediction::Simulation }));
    EXPECT_NE(Verbs.Revision(hold), before);
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation operation;
    const VerbBindingToken token = dispatcher.Bind(hold, operation);
    EXPECT_EQ(dispatcher.AcquireLease(stale, {}, Holder).Status, VerbAdmission::StaleBinding);
}

TEST_F(VerbLeaseTest, OnlyALeaseThatCompletesIsAskedHowItStands)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.timed", .Kind = VerbKind::Lease, .Completes = true }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation held;
    RecordingOperation timed;
    const VerbBindingToken heldToken = dispatcher.Bind(Verbs.Find("test.hold"), held);
    const VerbBindingToken timedToken = dispatcher.Bind(Verbs.Find("test.timed"), timed);

    const World world;
    EXPECT_EQ(dispatcher.StandingOf(world, Verbs.Find("test.hold"), Holder), LeaseStanding::Held);
    EXPECT_TRUE(held.Calls.empty()) << "a lease that never completes is never asked, so an old provider never sees a probe";

    for (const LeaseStanding standing : { LeaseStanding::Held, LeaseStanding::Completed, LeaseStanding::Failed })
    {
        timed.Standing = standing;
        EXPECT_EQ(dispatcher.StandingOf(world, Verbs.Find("test.timed"), Holder), standing);
    }
    ASSERT_EQ(timed.Calls.size(), 3u);
    EXPECT_EQ(timed.Calls[0].Step, LeaseStep::Probe);
    EXPECT_EQ(timed.Calls[0].Owner, Holder);
}

TEST_F(VerbLeaseTest, AHoldWhoseOwnerHasEndedIsReleasedOnce)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation operation;
    const VerbId hold = Verbs.Find("test.hold");
    const VerbBindingToken token = dispatcher.Bind(hold, operation);
    const CompiledVerbBinding binding = Compile("test.hold");
    World world;
    const EntityId lives = world.CreateEntity();
    const EntityId ends = world.CreateEntity();
    for (const LeaseOwner owner : { LeaseOwner{ lives, 1 }, LeaseOwner{ ends, 1 }, LeaseOwner{ ends, 2 }, LeaseOwner{ ends, 3 } })
        ASSERT_TRUE(dispatcher.AcquireLease(binding, {}, owner).Accepted());
    ASSERT_EQ(dispatcher.ReleaseLease(hold, { ends, 2 }), VerbAdmission::Accepted);
    EXPECT_EQ(dispatcher.LeasesHeld(), 3u);
    operation.Calls.clear();

    dispatcher.ReleaseAbandoned(world, 40);
    EXPECT_TRUE(operation.Calls.empty()) << "every owner is still there";
    world.DestroyEntity(ends);
    dispatcher.ReleaseAbandoned(world, 41);
    ASSERT_EQ(operation.Calls.size(), 2u) << "the one already let go is not let go again";
    EXPECT_EQ(operation.Calls[0].Owner, (LeaseOwner{ ends, 1 }));
    EXPECT_EQ(operation.Calls[1].Owner, (LeaseOwner{ ends, 3 }));
    EXPECT_EQ(operation.Calls[1].Step, LeaseStep::Release);
    EXPECT_EQ(operation.Calls[1].Tick, 40u) << "as of the tick its owner ended in";
    EXPECT_EQ(dispatcher.LeasesHeld(), 1u);
    dispatcher.ReleaseAbandoned(world, 42);
    EXPECT_EQ(operation.Calls.size(), 2u);
}

TEST_F(VerbLeaseTest, AHoldTakenAgainIsOneHoldAndARefusedOneIsNone)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    VerbDispatcher dispatcher(Verbs);
    const CompiledVerbBinding binding = Compile("test.hold");
    EXPECT_FALSE(dispatcher.AcquireLease(binding, {}, Holder).Accepted()) << "nothing implements it";
    EXPECT_EQ(dispatcher.LeasesHeld(), 0u);
    RecordingOperation operation;
    const VerbBindingToken token = dispatcher.Bind(Verbs.Find("test.hold"), operation);
    ASSERT_TRUE(dispatcher.AcquireLease(binding, {}, Holder).Accepted());
    ASSERT_TRUE(dispatcher.AcquireLease(binding, {}, Holder).Accepted());
    EXPECT_EQ(dispatcher.LeasesHeld(), 1u);
}

// Two holders on one entity each have their own keys, so letting one go leaves the other's.
TEST_F(VerbLeaseTest, AHolderLetsGoOfWhatIsUnderItsKeysNewestFirst)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation operation;
    const VerbBindingToken token = dispatcher.Bind(Verbs.Find("test.hold"), operation);
    const CompiledVerbBinding binding = Compile("test.hold");
    const LeaseKeys gate(Holder.Entity, "gate", 1);
    const LeaseKeys music(Holder.Entity, "music", 1);
    for (const LeaseOwner owner : { gate.Owner(5), music.Owner(5), gate.Owner(0xFFFF), gate.Owner(0) })
        ASSERT_TRUE(dispatcher.AcquireLease(binding, {}, owner).Accepted());
    // Taken again, it is where it was in the order.
    ASSERT_TRUE(dispatcher.AcquireLease(binding, {}, gate.Owner(5)).Accepted());
    ASSERT_EQ(dispatcher.LeasesUnder(gate).size(), 3u);
    operation.Calls.clear();

    dispatcher.ReleaseLeases(gate, {}, [&](const HeldLease& held) { return gate.NumberOf(held.Owner) != 0; });
    ASSERT_EQ(operation.Calls.size(), 2u);
    EXPECT_EQ(operation.Calls[0].Owner, gate.Owner(0xFFFF));
    EXPECT_EQ(operation.Calls[1].Owner, gate.Owner(5));
    dispatcher.ReleaseLeases(gate, {});
    ASSERT_EQ(operation.Calls.size(), 3u);
    EXPECT_EQ(operation.Calls[2].Owner, gate.Owner(0));
    ASSERT_EQ(dispatcher.LeasesUnder(music).size(), 1u);
    EXPECT_EQ(dispatcher.LeasesUnder(music)[0].Owner, music.Owner(5));
}

TEST_F(VerbLeaseTest, OnlyALeaseCompletes)
{
    EXPECT_FALSE(Declare(Verbs, { .Name = "test.once", .Completes = true }));
}

TEST_F(VerbLeaseTest, OnlyALeaseThatUpdatesIsGivenNewArgumentsForAHold)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.beam", .Kind = VerbKind::Lease, .Updates = true }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation held;
    RecordingOperation beam;
    const VerbBindingToken heldToken = dispatcher.Bind(Verbs.Find("test.hold"), held);
    const VerbBindingToken beamToken = dispatcher.Bind(Verbs.Find("test.beam"), beam);

    EXPECT_EQ(dispatcher.UpdateLease(Compile("test.hold"), {}, Holder).Status, VerbAdmission::KindMismatch);
    EXPECT_TRUE(held.Calls.empty()) << "a lease that declares no update is never sent one";

    EXPECT_TRUE(dispatcher.AcquireLease(Compile("test.beam"), {}, Holder).Accepted());
    EXPECT_TRUE(dispatcher.UpdateLease(Compile("test.beam"), {}, Holder).Accepted());
    EXPECT_EQ(dispatcher.UpdateLease(Compile("test.beam"), {}, LeaseOwner{}).Status, VerbAdmission::InvalidArguments);
    ASSERT_EQ(beam.Calls.size(), 2u);
    EXPECT_EQ(beam.Calls[1].Step, LeaseStep::Update);
    EXPECT_EQ(beam.Calls[1].Owner, Holder);
    EXPECT_TRUE(beam.Calls[1].HadArguments);
}

TEST_F(VerbLeaseTest, AHoldGivenNewArgumentsIsHeldOnWhatTheyNameNow)
{
    VerbDefinition definition;
    definition.Name = "test.beam";
    definition.Kind = VerbKind::Lease;
    definition.Completes = true;
    definition.Updates = true;
    definition.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "on", "On"));
    definition.HeldOn = 0;
    VerbRegistrationScope scope(Verbs, "test");
    (void)scope.Declare(std::move(definition));
    ASSERT_TRUE(scope.Commit());
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation beam;
    const VerbBindingToken token = dispatcher.Bind(Verbs.Find("test.beam"), beam);
    VerbBindingDesc desc;
    desc.Key = "test.beam.binding";
    desc.KeyId = MakeVerbBindingKey(desc.Key);
    desc.VerbName = "test.beam";
    VerbBindingArgument on;
    on.Key = "on";
    on.Source = VerbArgumentSource::Input;
    on.Text = "which";
    desc.Arguments = { on };
    desc.Inputs = { "which" };
    CompiledVerbBinding binding;
    std::vector<std::string> errors;
    ASSERT_TRUE(CompileVerbBinding(desc, VerbBindingEnvironment{ .Verbs = &Verbs }, binding, errors));

    World world;
    const EntityId first = world.CreateEntity();
    const EntityId second = world.CreateEntity();
    const LeaseOwner owner{ .Entity = world.CreateEntity(), .Key = 1 };
    AuthoredValue input = AuthoredValue::Entity(first);
    ASSERT_TRUE(dispatcher.AcquireLease(binding, { &input, 1 }, owner).Accepted());
    input = AuthoredValue::Entity(second);
    ASSERT_TRUE(dispatcher.UpdateLease(binding, { &input, 1 }, owner).Accepted());
    world.DestroyEntity(first);
    EXPECT_EQ(dispatcher.StandingOf(world, binding.Verb, owner), LeaseStanding::Held)
        << "it was moved off the entity that ended";
    world.DestroyEntity(second);
    EXPECT_EQ(dispatcher.StandingOf(world, binding.Verb, owner), LeaseStanding::Failed);
    EXPECT_EQ(dispatcher.LeasesHeld(), 1u) << "an update is the same hold";
}

TEST_F(VerbLeaseTest, OnlyALeaseUpdates)
{
    EXPECT_FALSE(Declare(Verbs, { .Name = "test.once", .Updates = true }));
}

TEST_F(VerbLeaseTest, AShownHoldTakenAgainIsUpdatedWhenItsLeaseUpdatesAndAcquiredAgainWhenItDoesNot)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.hold", .Kind = VerbKind::Lease }));
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.beam", .Kind = VerbKind::Lease, .Updates = true }));
    VerbDispatcher dispatcher(Verbs);
    RecordingOperation held;
    RecordingOperation beam;
    const VerbBindingToken heldToken = dispatcher.Bind(Verbs.Find("test.hold"), held);
    const VerbBindingToken beamToken = dispatcher.Bind(Verbs.Find("test.beam"), beam);
    World world;
    PresentedHolds holds("test");
    const PresentedHoldName heldName{ .Of = Holder.Entity, .What = 1 };
    const PresentedHoldName beamName{ .Of = Holder.Entity, .What = 2 };
    const auto pass = [&](std::uint64_t tick, const std::function<void()>& name) {
        holds.BeginPass(tick);
        name();
        holds.EndPass(dispatcher, {});
    };
    const auto takeBoth = [&] {
        holds.Take(dispatcher, heldName, Compile("test.hold"), {}, {});
        holds.Take(dispatcher, beamName, Compile("test.beam"), {}, {});
    };

    pass(1, takeBoth);
    pass(2, takeBoth);
    ASSERT_EQ(held.Calls.size(), 2u);
    EXPECT_EQ(held.Calls[1].Step, LeaseStep::Acquire) << "taken again in place of the one before";
    ASSERT_EQ(beam.Calls.size(), 2u);
    EXPECT_EQ(beam.Calls[1].Step, LeaseStep::Update);

    pass(3, [&] {
        EXPECT_TRUE(holds.Keep(dispatcher, world, heldName));
        EXPECT_TRUE(holds.Keep(dispatcher, world, beamName));
        holds.Follow(dispatcher, beamName, Compile("test.beam"), {}, {});
    });
    EXPECT_EQ(beam.Calls.size(), 2u) << "followed with what it holds with, it is left alone";

    pass(4, [] {});
    EXPECT_EQ(held.Calls.back().Step, LeaseStep::Release);
    EXPECT_EQ(beam.Calls.back().Step, LeaseStep::Release);
    EXPECT_EQ(holds.Count(), 0u);
}

// The machines that are told of a lease are told no frame of it, so the authority may not go by one either.
TEST_F(VerbLeaseTest, OnlyWhatIsShownOnceIsToldWhichWayItFalls)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.glow", .Kind = VerbKind::Lease, .Scope = AuthoredScope::Cosmetic,
                                 .Prediction = AuthoredPrediction::Presentation }));
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.flash", .Scope = AuthoredScope::Cosmetic,
                                 .Prediction = AuthoredPrediction::Presentation }));
    RecordingOperation operation;
    VerbDispatcher dispatcher(Verbs);
    const VerbBindingToken glow = dispatcher.Bind(Verbs.Find("test.glow"), operation);
    const VerbBindingToken flash = dispatcher.Bind(Verbs.Find("test.flash"), operation);
    EXPECT_TRUE(dispatcher.AcquireLease(Compile("test.glow"), {}, Holder).Accepted());
    EXPECT_TRUE(dispatcher.Invoke(Compile("test.flash"), {}).Accepted());
    ASSERT_EQ(operation.Calls.size(), 2u);
    EXPECT_FALSE(operation.Calls[0].HadGravityFrame);
    EXPECT_TRUE(operation.Calls[1].HadGravityFrame);
}

#ifndef NDEBUG
// It is kept until the pass ends, and what the frame was borrowed from need not be.
TEST_F(VerbLeaseTest, AHoldWhoseSourceNamesAGravityFrameIsRefusedLoudly)
{
    ASSERT_TRUE(Declare(Verbs, { .Name = "test.glow", .Kind = VerbKind::Lease, .Scope = AuthoredScope::Cosmetic,
                                 .Prediction = AuthoredPrediction::Presentation }));
    VerbDispatcher dispatcher(Verbs);
    PresentedHolds holds("test");
    const CompiledVerbBinding glow = Compile("test.glow");
    const GravityFrame passing;
    holds.BeginPass(1);
    EXPECT_DEATH(holds.Take(dispatcher, { .Of = EntityId{ 1, 1 } }, glow, {}, { .GravityFrame = &passing }),
                 "a lease takes no gravity frame");
}
#endif
