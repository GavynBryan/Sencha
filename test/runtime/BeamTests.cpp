#include <gtest/gtest.h>

#include "AttachmentFixture.h"
#include "GeneratedVerbCall.h"

#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <beam/BeamVerbs.h>
#include <beam/Beams.h>
#include <span/Span.h>
#include <time/SimClock.h>

#include <optional>
#include <string>

using namespace attach_test;

namespace
{
struct Beams : ::testing::Test, AttachFixture
{
    VerbRegistry Registry;
    VerbDispatcher Verbs{ Registry };
    FixedSimulationLoop Clock{ 1.0 / 60.0 };
    std::optional<BeamOperations> Operations;
    LeaseOwner Holder;

    Beams()
    {
        Entities.AddResource<BeamState>(Entities);
        Operations.emplace(Entities, Clock, Verbs);
        Holder = { .Entity = Body, .Key = 9 };
    }

    static AuthoredValue Point(const Vec3d& at)
    {
        return AuthoredValue::Vector({ .Components = { at.X, at.Y, at.Z, 0.0 }, .Length = 3 });
    }

    // vfx.beam_hold from the body's hand, ending as `end` says.
    VerbAdmission Hold(LeaseStep step, std::string_view follows, const AuthoredValue& point = {},
                       const AuthoredValue& target = {}, float range = 30.0f)
    {
        AuthoredArguments arguments(13);
        arguments.Set(0, AuthoredValue::Entity(Body));
        arguments.Set(1, AuthoredValue::Asset(AssetRef{ AssetType::StaticMesh, "asset://meshes/prop.smesh" }));
        arguments.Set(2, AuthoredValue::Asset(AssetRef{ AssetType::Material, "asset://materials/prop.smat" }));
        arguments.Set(3, AuthoredValue::Enum(std::string(follows)));
        arguments.Set(4, point);
        arguments.Set(5, target);
        arguments.Set(6, AuthoredValue::Float(range));
        arguments.Set(7, AuthoredValue::String("hand_r"));
        arguments.Set(9, AuthoredValue::Float(0.1));
        arguments.Set(11, AuthoredValue::Float(0.0));
        arguments.Set(12, AuthoredValue::Float(0.0));
        VerbInvocation call;
        call.Arguments = step == LeaseStep::Release ? nullptr : &arguments;
        call.Step = step;
        call.Owner = Holder;
        return CallGeneratedVerb(*Operations, AuthoredApiDefinition<BeamOperations>::Name_Hold, call).Status;
    }

    VerbAdmission Timed(const Vec3d& to, float seconds)
    {
        AuthoredArguments arguments(9);
        arguments.Set(0, AuthoredValue::Entity(Body));
        arguments.Set(1, Point(to));
        arguments.Set(2, AuthoredValue::Asset(AssetRef{ AssetType::StaticMesh, "asset://meshes/prop.smesh" }));
        arguments.Set(3, AuthoredValue::Asset(AssetRef{ AssetType::Material, "asset://materials/prop.smat" }));
        arguments.Set(6, AuthoredValue::Float(0.1));
        arguments.Set(7, AuthoredValue::Float(seconds));
        arguments.Set(8, AuthoredValue::Float(0.0));
        VerbInvocation call;
        call.Arguments = &arguments;
        return CallGeneratedVerb(*Operations, AuthoredApiDefinition<BeamOperations>::Name_Beam, call).Status;
    }

    void Frame()
    {
        PlaceAttachments(Entities, 1.0);
        PlaceBeams(Entities, Clock, 1.0);
        PlaceSpans(Entities, 1.0);
    }

    void Ticks(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            (void)Clock.BeginFixedTick();
            Clock.EndFixedTick();
        }
    }

    [[nodiscard]] std::size_t Shown() const { return Entities.GetResource<BeamState>().Count(); }

    [[nodiscard]] EntityId Drawn() const
    {
        EntityId found;
        const World& reader = Entities;
        reader.ForEachComponent<SpanEnds>([&](EntityId entity, const SpanEnds&) { found = entity; });
        return found;
    }

    // Where the hand's socket is at bind: the hand two up, the socket half a metre along +Z.
    static Vec3d Hand() { return Vec3d(0.0f, 2.0f, 0.5f); }
};
} // namespace

TEST_F(Beams, AHeldBeamRunsFromItsSocketToItsPointAndMovesThereWithoutStartingAgain)
{
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Hand() + Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    Frame();
    const EntityId drawn = Drawn();
    ASSERT_TRUE(drawn.IsValid());
    EXPECT_NEAR(Local(drawn).Scale.Z, 5.0f, 1.0e-4f);
    EXPECT_NEAR(Local(drawn).Scale.X, 0.1f, 1.0e-6f) << "as wide as it was told";

    ASSERT_EQ(Hold(LeaseStep::Update, "point", Point(Hand() + Vec3d(0.0f, 0.0f, -8.0f))), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(Drawn(), drawn) << "the same beam, moved";
    EXPECT_NEAR(Local(drawn).Scale.Z, 8.0f, 1.0e-4f);
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Hand() + Vec3d(0.0f, 0.0f, -8.0f))), VerbAdmission::Accepted);
    EXPECT_EQ(Shown(), 1u) << "acquired again, as a replay does, it is still one beam";
}

TEST_F(Beams, AHeldBeamEndsAtATargetOrAlongItsStartsAim)
{
    const EntityId target = Entities.CreateEntity(kZone);
    const Transform3f at(Vec3d(3.0f, 2.0f, 0.5f), Quatf::Identity(), Vec3d::One());
    (void)ComponentStorageTraits<LocalTransform>::Add(Entities, target, LocalTransform{ at });
    ASSERT_EQ(Hold(LeaseStep::Acquire, "target", {}, AuthoredValue::Entity(target)), VerbAdmission::Accepted);
    Frame();
    EXPECT_NEAR(Local(Drawn()).Scale.Z, 3.0f, 1.0e-4f);

    ASSERT_EQ(Hold(LeaseStep::Update, "aim", {}, {}, 7.0f), VerbAdmission::Accepted);
    Frame();
    EXPECT_NEAR(Local(Drawn()).Scale.Z, (Vec3d(0.0f, 0.0f, -7.0f) - Hand()).Magnitude(), 1.0e-4f)
        << "seven metres along the body's aim, from its origin";

    EXPECT_EQ(Hold(LeaseStep::Update, "target"), VerbAdmission::InvalidArguments) << "a target end names no target";
}

TEST_F(Beams, ABeamGoesWhenLetGoWhenItsHolderGoesAndWhenItsTimeIsUp)
{
    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    Frame();
    const EntityId drawn = Drawn();
    ASSERT_EQ(Hold(LeaseStep::Release, "point"), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(Shown(), 0u);
    EXPECT_FALSE(Entities.IsAlive(drawn)) << "its owner ends what it drew with";

    ASSERT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 0.1f), VerbAdmission::Accepted);
    Frame();
    EXPECT_EQ(Shown(), 1u);
    Ticks(7);
    Frame();
    EXPECT_EQ(Shown(), 0u) << "a tenth of a second is six ticks";

    ASSERT_EQ(Hold(LeaseStep::Acquire, "point", Point(Vec3d(0.0f, 0.0f, -5.0f))), VerbAdmission::Accepted);
    Frame();
    Entities.DestroyEntity(Body);
    Frame();
    Frame();
    EXPECT_EQ(Shown(), 0u) << "its holder, which it starts at, is gone";
}

TEST_F(Beams, PastTheMostBeamsANewOneIsRefusedAndCounted)
{
    for (std::size_t i = 0; i < kMostBeams; ++i)
        ASSERT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 1.0f), VerbAdmission::Accepted);
    EXPECT_EQ(Timed(Vec3d(0.0f, 0.0f, -5.0f), 1.0f), VerbAdmission::QueueFull);
    EXPECT_EQ(Entities.GetResource<BeamState>().Overflowed(), 1u);
}

TEST(BeamsUnpresented, AMachineThatPresentsNothingShowsNoBeam)
{
    AttachFixture fixture(false);
    VerbRegistry registry;
    VerbDispatcher verbs(registry);
    FixedSimulationLoop clock(1.0 / 60.0);
    fixture.Entities.AddResource<BeamState>(fixture.Entities);
    BeamOperations operations(fixture.Entities, clock, verbs);
    AuthoredArguments arguments(9);
    arguments.Set(0, AuthoredValue::Entity(fixture.Body));
    arguments.Set(1, AuthoredValue::Vector({ .Components = { 0.0, 0.0, -5.0, 0.0 }, .Length = 3 }));
    arguments.Set(2, AuthoredValue::Asset(AssetRef{ AssetType::StaticMesh, "asset://meshes/prop.smesh" }));
    arguments.Set(3, AuthoredValue::Asset(AssetRef{ AssetType::Material, "asset://materials/prop.smat" }));
    arguments.Set(6, AuthoredValue::Float(0.1));
    arguments.Set(7, AuthoredValue::Float(0.1));
    arguments.Set(8, AuthoredValue::Float(0.0));
    VerbInvocation call;
    call.Arguments = &arguments;
    EXPECT_EQ(CallGeneratedVerb(operations, AuthoredApiDefinition<BeamOperations>::Name_Beam, call).Status,
              VerbAdmission::Unavailable);
}
