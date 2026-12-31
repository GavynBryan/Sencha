// When a character's foot meets the ground: which ticks are steps and which are landings, and the cues
// they are presented with on the surface it met.

#include <gtest/gtest.h>

#include <abilities/CuePresentationData.h>
#include <abilities/CuePresentationLibrary.h>
#include <app/FootfallCueSystem.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/FootfallSystem.h>
#include <time/ActorTime.h>

#include <memory>
#include <string>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
const Vec3d kGround{ 1.0f, 2.0f, 3.0f };

SupportState OnGround(GameplayTagId kind = {}, float arrivalSpeed = 0.0f)
{
    SupportState support;
    support.Kind = SupportKind::Stable;
    support.ContactPoint = kGround;
    support.Normal = Vec3d::Up();
    support.SurfaceKind = kind;
    support.ArrivalSpeed = arrivalSpeed;
    return support;
}

SupportState ArrivedAt(float speed)
{
    return OnGround({}, speed);
}

StrideCycle Striding(float from, float to)
{
    return { .Position = to, .PreviousPosition = from, .GroundSpeed = 3.0f };
}

// One character whose facts a test sets as a tick's movement would.
struct Walker
{
    World Entities;
    EntityId Character;
    FootfallSystem System;

    explicit Walker(const Footfalls& authored = {})
    {
        Entities.RegisterComponent<StrideCycle>();
        Entities.RegisterComponent<FootfallState>();
        Entities.RegisterComponent<Footfalls>();
        Entities.RegisterComponent<SupportState>();
        Entities.RegisterComponent<ActorTime>();
        Character = Entities.CreateEntity();
        Entities.AddComponent(Character, authored);
        Entities.AddComponent(Character, SupportState{});
        Entities.AddComponent(Character, ActorTime{});
    }

    const std::vector<Footfall>& Tick(const SupportState& support, StrideCycle stride = {})
    {
        *Entities.TryGet<SupportState>(Character) = support;
        *Entities.TryGet<StrideCycle>(Character) = stride;
        System.Step(Entities, kDt);
        return Entities.GetResource<FootfallLog>().Rows;
    }

    void Fall(int ticks)
    {
        for (int i = 0; i < ticks; ++i)
            EXPECT_TRUE(Tick({}).empty());
    }
};
} // namespace

TEST(Footfall, AFootComesDownAtTheStartOfAStrideAndHalfWay)
{
    EXPECT_FALSE(Stepped(Striding(0.1f, 0.3f)));
    EXPECT_TRUE(Stepped(Striding(0.4f, 0.5f)));
    EXPECT_FALSE(Stepped(Striding(0.5f, 0.9f)));
    EXPECT_TRUE(Stepped(Striding(0.9f, 0.1f)));
    EXPECT_FALSE(Stepped(Striding(0.5f, 0.5f)));
}

TEST(Footfall, AStepSaysWhoWhereHowFastAndOnWhat)
{
    Walker walker;
    const GameplayTagId metal{ 7 };
    const std::vector<Footfall>& steps = walker.Tick(OnGround(metal), Striding(0.45f, 0.55f));
    ASSERT_EQ(steps.size(), 1u);
    EXPECT_EQ(steps[0].Entity, walker.Character);
    EXPECT_EQ(steps[0].Cause, FootfallCause::Step);
    EXPECT_FLOAT_EQ(steps[0].Speed, 3.0f);
    EXPECT_EQ(steps[0].Point, kGround);
    EXPECT_EQ(steps[0].SurfaceKind, metal);
    EXPECT_TRUE(walker.Tick(OnGround(metal), Striding(0.55f, 0.65f)).empty()) << "a step outlived its tick";
}

TEST(Footfall, OnlyStableGroundIsSteppedOn)
{
    Walker walker;
    SupportState steep = OnGround();
    steep.Kind = SupportKind::Steep;
    EXPECT_TRUE(walker.Tick(steep, Striding(0.45f, 0.55f)).empty());
    EXPECT_TRUE(walker.Tick({}, Striding(0.45f, 0.55f)).empty());
}

TEST(Footfall, ALandingIsNotedOnceWithTheSpeedIntoTheGround)
{
    Walker walker;
    walker.Fall(20);
    const std::vector<Footfall>& landed = walker.Tick(ArrivedAt(9.0f), Striding(0.45f, 0.55f));
    ASSERT_EQ(landed.size(), 1u) << "a step on the tick of a landing is the landing alone";
    EXPECT_EQ(landed[0].Cause, FootfallCause::Landing);
    EXPECT_FLOAT_EQ(landed[0].Speed, 9.0f);
    EXPECT_TRUE(walker.Tick(ArrivedAt(9.0f)).empty()) << "it is still there";
}

TEST(Footfall, AJumpBeforeItHasBeenSeenToStandIsNotNoted)
{
    Walker walker;
    NoteJumped(walker.Entities, walker.Character, true);
    EXPECT_TRUE(walker.Tick({}).empty()) << "as on the first tick after a load";
}

TEST(Footfall, AJumpIsNotedOnceThoughNothingStepsTheCharacterAfter)
{
    Walker walker;
    (void)walker.Tick(OnGround());
    NoteJumped(walker.Entities, walker.Character, true);
    EXPECT_EQ(walker.Tick({}).size(), 1u);
    EXPECT_TRUE(walker.Tick({}).empty());
}

TEST(Footfall, AJumpIsNotedOnceWhereItPushedOff)
{
    Walker walker;
    const GameplayTagId metal{ 7 };
    (void)walker.Tick(OnGround(metal));
    NoteJumped(walker.Entities, walker.Character, true);
    const std::vector<Footfall>& jumped = walker.Tick({});
    ASSERT_EQ(jumped.size(), 1u);
    EXPECT_EQ(jumped[0].Cause, FootfallCause::Jump);
    EXPECT_EQ(jumped[0].Point, kGround);
    EXPECT_EQ(jumped[0].SurfaceKind, metal);
    NoteJumped(walker.Entities, walker.Character, false);
    walker.Fall(20);
}

TEST(Footfall, ComingDownGentlyIsNoLanding)
{
    Walker walker(Footfalls{ .LeastLandSpeed = 2.0f });
    walker.Fall(20);
    EXPECT_TRUE(walker.Tick(ArrivedAt(1.9f)).empty());
    walker.Fall(20);
    EXPECT_EQ(walker.Tick(ArrivedAt(2.0f)).size(), 1u);
}

TEST(Footfall, NeitherAppearingOnTheGroundNorABumpIsALanding)
{
    Walker walker;
    EXPECT_TRUE(walker.Tick(ArrivedAt(5.0f)).empty()) << "it appeared on the ground";
    walker.Fall(2);
    EXPECT_TRUE(walker.Tick(ArrivedAt(5.0f)).empty()) << "it ran over a bump";
}

TEST(Footfall, ASlowedCharacterIsOffTheGroundInItsOwnTime)
{
    Walker walker;
    walker.Entities.TryGet<ActorTime>(walker.Character)->ScaleQ16 = kActorTimeOne / 10;
    walker.Fall(20);
    EXPECT_TRUE(walker.Tick(ArrivedAt(5.0f)).empty()) << "twenty ticks are two of its own";
    walker.Fall(80);
    EXPECT_EQ(walker.Tick(ArrivedAt(5.0f)).size(), 1u);
}

TEST(Footfall, AddingTheComponentBringsWhatCountsItsSteps)
{
    Walker walker;
    EXPECT_NE(walker.Entities.TryGet<StrideCycle>(walker.Character), nullptr);
    EXPECT_NE(walker.Entities.TryGet<FootfallState>(walker.Character), nullptr);
}

TEST(FootfallCue, StrengthFollowsSpeedAndAHardLandingHasItsOwnCue)
{
    const GameplayTagId step{ 1 }, land{ 2 }, hard{ 3 };
    Footfalls authored{ .StepCue = step, .FullStepSpeed = 6.0f, .LandCue = land, .FullLandSpeed = 12.0f,
                        .HardLandCue = hard, .HardLandSpeed = 8.0f };
    const auto cueAt = [&](FootfallCause cause, float speed) {
        return CueOf(authored, Footfall{ .Cause = cause, .Speed = speed });
    };
    EXPECT_EQ(cueAt(FootfallCause::Step, 3.0f).Cue, step);
    EXPECT_FLOAT_EQ(cueAt(FootfallCause::Step, 3.0f).Strength, 0.5f);
    EXPECT_FLOAT_EQ(cueAt(FootfallCause::Step, 60.0f).Strength, 1.0f);
    EXPECT_EQ(cueAt(FootfallCause::Landing, 7.9f).Cue, land);
    EXPECT_EQ(cueAt(FootfallCause::Landing, 8.0f).Cue, hard);
    EXPECT_FLOAT_EQ(cueAt(FootfallCause::Landing, 9.0f).Strength, 0.75f);
    authored.HardLandCue = {};
    EXPECT_EQ(cueAt(FootfallCause::Landing, 30.0f).Cue, land) << "with no hard cue every landing is the same one";
}

TEST(FootfallCueSystem, PresentsAStepWithTheRowOfWhatItIsOn)
{
    struct Heard
    {
        std::vector<std::string> Sounds;
        VerbAdmission Invoke(const VerbInvocation& invocation)
        {
            std::string_view name;
            EXPECT_TRUE(invocation.Arguments->TryGetString(0, name));
            Sounds.emplace_back(name);
            return VerbAdmission::Accepted;
        }
    } heard;

    Walker walker;
    World& world = walker.Entities;
    InstallAuthoredVocabulary(world);
    GameplayTagRegistry& tags = world.AddResource<GameplayTagRegistry>();
    const GameplayTagId step = *tags.RegisterTag("cue.step");
    const GameplayTagId metal = *tags.RegisterTag("Surface.Metal");
    {
        VerbRegistrationScope scope(*FindVerbRegistry(world), "test");
        VerbDefinition say;
        say.Name = "test.say";
        say.Scope = AuthoredScope::Cosmetic;
        say.Prediction = AuthoredPrediction::Presentation;
        say.Arguments.Children = { MakeDataField(DataFieldKind::String, "name", "Name") };
        ASSERT_TRUE(scope.Declare(std::move(say)));
        ASSERT_TRUE(scope.Commit());
    }
    CuePresentationDeclaration declaration;
    std::vector<AssetRef> dependencies;
    std::vector<std::string> errors;
    ASSERT_TRUE(CompileCuePresentation(*JsonParse(R"({ "cues": [ { "key": "step", "cue": "cue.step", "by_surface": [
        { "surface": "Surface.Metal", "once": [ { "verb": "test.say", "arguments": { "name": { "const": "clang" } } } ] },
        { "once": [ { "verb": "test.say", "arguments": { "name": { "const": "tap" } } } ] } ] } ] })"),
                                       declaration, dependencies, errors))
        << errors.front();
    world.AddResource<CuePresentationLibrary>().Declare("asset://step.sdata", declaration, world, errors);
    ASSERT_TRUE(errors.empty()) << errors.front();
    world.TryGet<Footfalls>(walker.Character)->StepCue = step;

    VerbDispatcher verbs(*FindVerbRegistry(world));
    const VerbBindingToken bound = verbs.Bind(verbs.Registry().Find("test.say"), heard);
    FootfallCueSystem cues(verbs);
    cues.Present(world, 0);
    (void)walker.Tick(OnGround(metal), Striding(0.45f, 0.55f));
    cues.Present(world, 1);
    (void)walker.Tick(OnGround(), Striding(0.95f, 0.05f));
    cues.Present(world, 2);
    (void)walker.Tick(OnGround(), Striding(0.05f, 0.15f));
    cues.Present(world, 3);
    EXPECT_EQ(heard.Sounds, (std::vector<std::string>{ "clang", "tap" }));
}
