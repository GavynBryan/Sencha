// `aim.start`: where a shot of the actor's sets out, for the flash and the sound of it (docs/gameplay/abilitykit.md,
// "Ability definitions"). `aim.origin` stays in the space the actor stands in.

#include "OpeningsInWalls.h"

#include <abilities/AbilityCueLog.h>
#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityEffectGrants.h>
#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityPredictionJournal.h>
#include <abilities/AbilityRequestQueue.h>
#include <abilities/AbilityRequestRefusals.h>
#include <abilities/AbilityWrappingCount.h>
#include <app/AbilityHeldPoints.h>
#include <app/EngineVocabulary.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <controller/AimOrigin.h>
#include <core/json/JsonParser.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <input/InputActionVocabulary.h>
#include <time/ActorTimeSystem.h>
#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace openings_in_walls;

namespace
{
constexpr std::string_view kShot = R"({
    "input_default": { "action": "Input.PrimaryFire" },
    "prediction": "simulation",
    "locals": [ { "key": "l_hit", "type": "hit" }, { "key": "l_muzzle", "type": "vec3" },
                { "key": "l_struck", "type": "vec3" } ],
    "phases": [ { "key": "p_fire", "while": { "every": 1, "ops": [
        { "key": "o_muzzle", "op": "set", "local": "l_muzzle", "from": { "port": "aim.start" } },
        { "key": "o_pulse_flash", "op": "cue", "cue": "cue.flash", "at": { "local": "l_muzzle" } },
        { "key": "o_pulse_eye", "op": "cue", "cue": "cue.eye", "at": { "port": "aim.origin" } },
        { "key": "o_pulse_impact", "op": "cue", "cue": "cue.impact", "when": { "key": "w_pulse_struck", "hit": "l_hit" },
          "at": { "local": "l_hit" } } ] },
      "enter": [
        { "key": "o_flash", "op": "cue", "cue": "cue.flash", "at": { "port": "aim.start" } },
        { "key": "o_eye", "op": "cue", "cue": "cue.eye", "at": { "port": "aim.origin" } },
        { "key": "o_trace", "op": "query", "query": "physics.trace", "into": "l_hit",
          "arguments": { "origin": { "port": "aim.origin" }, "direction": { "port": "aim.direction" },
                         "range": { "const": 30.0 }, "ignore": { "port": "actor" } } },
        { "key": "o_impact", "op": "cue", "cue": "cue.impact", "when": { "key": "w_struck", "hit": "l_hit" },
          "at": { "local": "l_hit" } },
        { "key": "o_struck", "op": "set", "local": "l_struck", "when": { "key": "w_copied", "hit": "l_hit" },
          "from": { "local": "l_hit", "field": "point" } },
        { "key": "o_at_copy", "op": "cue", "cue": "cue.at_copy", "at": { "local": "l_struck" } } ],
      "then": [ { "key": "t_end", "to": "end" } ] } ] })";

enum class Runs : std::uint8_t
{
    AsTheAuthority,
    // Predicting its own pawn.
    AsTheOwner,
};

// Somebody who faces into the room's door and has the ability above. Their eye is `eyeAhead` metres ahead of their
// middle, or behind it where that is negative.
struct Shooting : OpeningsInWalls
{
    Shooting(Runs runs, float eyeAhead, std::uint32_t directions = DockDirectionBoth, const OpeningPair& door = {})
        : OpeningsInWalls(door, WallMadeOf::ABox, directions)
        , RunsHere(runs)
    {
        World& world = Entities();
        InstallAbilityKitVocabulary(world);
        world.EnsureResource<AbilityRequestQueue>();
        world.EnsureResource<AbilityRequestRefusals>();
        InstallAbilityGrantAdmission(world);
        world.EnsureResource<AbilityPredictionJournal>();
        world.EnsureResource<AbilityActivations>();
        InstallAuthoredVocabulary(world);
        for (const char* cue : { "cue.flash", "cue.eye", "cue.impact", "cue.at_copy" })
            (void)world.GetResource<GameplayTagRegistry>().RegisterTag(cue);
        EXPECT_TRUE(InstallEngineVocabulary(world));
        Actions.Rebuild(std::vector<InputActionDefinition>{ { .Name = "Input.PrimaryFire" } });
        world.SetResource(InputActionVocabulary{ &Actions, 1 });
        world.EnsureResource<InputActionState>().Configure(1);
        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(world));
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(world));
        Bound = BindAuthoredApi(nullptr, Queries.get(), Traces);
        Host = AbilityHost{ .Verbs = Verbs.get(),
                            .Queries = Queries.get(),
                            .FindHeldPoint = FindHeldPointsPastOpenings(&Sets) };

        world.AddComponent<AimOrigin>(Shooter, AimOrigin{ Vec3d::Forward() * eyeAhead });
        world.AddComponent<InputActionSourceRef>(Shooter, InputActionSourceRef{});
        world.AddComponent<AbilityGrants>(Shooter, AbilityGrants{});
        const AbilityId shot = DefineShot();
        const std::uint16_t entry = world.GetResource<AbilityGrantEntries>().Intern({ "g_shot", shot, {} });
        (void)GrantAbility(world, Shooter, shot, AbilityGrantKind::Authored, entry);
        if (runs == Runs::AsTheOwner)
        {
            world.SetResource(SimulationAuthority{ .Authoritative = false, .TickOffset = 0 });
            world.SetResource(PredictedSimulation{ .Entity = Shooter, .CommandTickOffset = 0 });
        }
    }

    AbilityId DefineShot()
    {
        AbilityDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<AbilityDiagnostic> diagnostics;
        EXPECT_TRUE(CompileAbilityDeclaration(*JsonParse(kShot), declaration, dependencies, diagnostics));
        AbilityDefinition definition;
        constexpr std::string_view kPath = "asset://abilities/shot.sdata";
        EXPECT_TRUE(ResolveAbilityDeclaration(declaration, kPath, MakeAbilityResolveEnvironment(Entities()), definition,
                                              diagnostics))
            << (diagnostics.empty() ? std::string() : diagnostics.front().Message);
        return Entities().GetResource<AbilityRegistry>().Define(kPath, std::move(definition));
    }

    // Facing in, their middle `metres` in front of the room's door.
    void FaceTheDoorFrom(float metres)
    {
        PlaceEntity(Shooter, { RoomDoor.TransformPoint(kOut * metres), RoomDoor.Rotation * Turned(0.0f, 180.0f),
                               Vec3d::One() });
    }
    void StepForward(float metres)
    {
        Transform3f pose = ShooterPose();
        pose.Position += pose.Rotation.RotateVector(Vec3d::Forward()) * metres;
        PlaceEntity(Shooter, pose);
    }

    // Presses and lets go, with ticks enough after it for its record to be gone.
    void Shoot()
    {
        AbilityTick(InputEdgeKind::Press);
        AbilityTick(InputEdgeKind::Release);
        AbilityTick(std::nullopt);
        AbilityTick(std::nullopt);
    }

    void AbilityTick(std::optional<InputEdgeKind> edge)
    {
        InputActionState& input = Entities().GetResource<InputActionState>();
        const std::span<InputActionValue> values = input.BeginTick(Now);
        if (edge)
            (void)input.TickEdgeStorage().Append(InputActionEdge{ .Action = 0, .Kind = *edge });
        values[0].Flags = edge == InputEdgeKind::Press ? InputActionFlags::Held : InputActionFlags::None;
        AdvanceActorTime(Entities(), Now);
        RunAbilityPass(Entities(), Host, FixedSimTime{ .DeltaSeconds = TickSeconds, .TickIndex = Now }, nullptr,
                       AbilitySettings{ .LingerTicks = 1 });
        ++Now;
    }

    // What the pulse of the shot made last gave: a flash at a copy of the muzzle's place, a cue at the eye, an impact.
    AbilityPulseCues LastPulse()
    {
        const auto records = AbilityRecordsOf(Entities(), Shooter);
        const auto shot = std::ranges::max_element(records, {}, &AbilityRecord::Sequence);
        EXPECT_NE(shot->State, AbilityRecordState::Free);
        return shot->PulseCues;
    }

    // The newest this machine made of `cue`.
    std::optional<AbilityCueEntry> LastCue(std::string_view cue)
    {
        const World& world = std::as_const(Entities());
        const AbilityCueLog* log = world.TryGet<AbilityCueLog>(Shooter);
        if (RunsHere == Runs::AsTheOwner)
        {
            const AbilityPredictedCues* guessed = world.TryGet<AbilityPredictedCues>(Shooter);
            log = guessed != nullptr ? &guessed->Log : nullptr;
        }
        std::optional<AbilityCueEntry> newest;
        const GameplayTagId tag = world.TryGetResource<GameplayTagRegistry>()->FindTag(cue);
        for (const AbilityCueEntry& entry : log != nullptr ? std::span(log->Entries) : std::span<const AbilityCueEntry>{})
            if (entry.Seq != 0 && entry.Cue == tag && (!newest || AbilityCountAfter(entry.Seq, newest->Seq)))
                newest = entry;
        return newest;
    }

    Runs RunsHere;
    InputActionRegistry Actions;
    std::unique_ptr<VerbDispatcher> Verbs;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    PhysicsQueryOperations Traces{ Physics, Entities(), &Sets };
    AuthoredApiBindings Bound;
    AbilityHost Host;
    std::uint64_t Now = 1;
};

constexpr float kStep = 0.25f;
// Off a whole number of steps, so that none ends on the plane itself. Few enough steps for one client to guess unanswered.
constexpr float kFrom = 6 * kStep + 0.013f;
constexpr int kSteps = 12;

void ExpectAt(const std::optional<AbilityCueEntry>& cue, const Vec3d& expected)
{
    ASSERT_TRUE(cue.has_value());
    EXPECT_LT((cue->Point - expected).Magnitude(), 1.0e-3f) << cue->Point << " and not " << expected;
}

// A shot on every step of a walk from the room through the door into the hall.
template <typename Check>
void WalkThroughShooting(Shooting& scene, Check&& check)
{
    scene.FaceTheDoorFrom(kFrom);
    float middlePastTheDoor = -kFrom;
    bool through = false;
    for (int step = 0; step < kSteps; ++step)
    {
        scene.Shoot();
        check(middlePastTheDoor);
        scene.StepForward(kStep);
        middlePastTheDoor += kStep;
        if (!through && middlePastTheDoor > 0.0f)
        {
            scene.GoThrough(DockSide::A);
            through = true;
        }
    }
    EXPECT_TRUE(through);
}
} // namespace

namespace
{
struct TakesAHeldPoint
{
    std::string_view Operation;
    std::string_view Argument;
    // An op that gives the argument PLACE.
    std::string_view Op;
};

constexpr TakesAHeldPoint kTakeAHeldPoint[] = {
    { "projectile.launch", "origin", R"({ "key": "o", "op": "invoke", "verb": "projectile.launch", "arguments": {
        "instigator": { "port": "actor" }, "projectile": { "asset": "asset://bolt.smap" }, "origin": PLACE } })" },
    { "interact.use", "origin", R"({ "key": "o", "op": "invoke", "verb": "interact.use", "arguments": {
        "activator": { "port": "actor" }, "range": { "const": 2.0 }, "origin": PLACE } })" },
    { "physics.trace", "origin", R"({ "key": "o", "op": "query", "query": "physics.trace", "into": "l_hit", "arguments": {
        "origin": PLACE, "direction": { "port": "aim.direction" }, "range": { "const": 2.0 } } })" },
    { "physics.ray_end", "origin", R"({ "key": "o", "op": "query", "query": "physics.ray_end", "into": "l_end",
        "arguments": { "origin": PLACE, "direction": { "port": "aim.direction" }, "range": { "const": 2.0 } } })" },
    { "physics.overlap", "position", R"({ "key": "o", "op": "query", "query": "physics.overlap", "into": "l_near",
        "arguments": { "position": PLACE, "radius": { "const": 2.0 } } })" },
};

// What declaring an ability says that runs `op` after a cue at aim.start, a local set from it, and a copy of that local
// taken a round of the phase later.
std::vector<AbilityDiagnostic> DiagnosticsOf(const World& world, std::string_view op, std::string_view place)
{
    std::string text(R"({ "input_default": { "action": "Input.PrimaryFire" },
        "locals": [ { "key": "l_hit", "type": "hit" }, { "key": "l_near", "type": "entities" },
                    { "key": "l_muzzle", "type": "vec3" }, { "key": "l_copy", "type": "vec3" }, { "key": "l_end", "type": "vec3" } ],
        "phases": [ { "key": "p_fire", "enter": [
            { "key": "o_flash", "op": "cue", "cue": "cue.flash", "at": { "port": "aim.start" } },
            { "key": "o_copy", "op": "set", "local": "l_copy", "from": { "local": "l_muzzle" } },
            { "key": "o_set", "op": "set", "local": "l_muzzle", "from": { "port": "aim.start" } },
            OP ], "then": [ { "key": "t_end", "to": "end" } ] } ] })");
    text.replace(text.find("OP ]"), 2, op);
    text.replace(text.find("PLACE"), 5, place);
    AbilityDeclaration declaration;
    std::vector<AssetRef> dependencies;
    std::vector<AbilityDiagnostic> diagnostics;
    EXPECT_TRUE(CompileAbilityDeclaration(*JsonParse(text), declaration, dependencies, diagnostics));
    EXPECT_TRUE(diagnostics.empty()) << diagnostics.front().Message;
    AbilityDefinition definition;
    (void)ResolveAbilityDeclaration(declaration, "asset://abilities/a.sdata", MakeAbilityResolveEnvironment(world),
                                    definition, diagnostics);
    return diagnostics;
}
} // namespace

TEST(AbilityAimStart, WhatFindsThePlaceItselfIsRefusedItAndACueIsNot)
{
    Shooting scene(Runs::AsTheAuthority, kGunLength);
    for (const TakesAHeldPoint& takes : kTakeAHeldPoint)
        for (const std::string_view place : { R"({ "port": "aim.start" })", R"({ "local": "l_muzzle" })",
                                              R"({ "local": "l_copy" })" })
        {
            SCOPED_TRACE(std::string(takes.Operation) + " at " + std::string(place));
            const std::vector<AbilityDiagnostic> refused = DiagnosticsOf(scene.Entities(), takes.Op, place);
            ASSERT_EQ(refused.size(), 1u);
            EXPECT_EQ(refused[0].Code, "past_openings_twice");
            EXPECT_EQ(refused[0].Severity, AbilityDiagnosticSeverity::Error);
            EXPECT_EQ(refused[0].ElementKey, "o");
            EXPECT_NE(refused[0].Message.find("'" + std::string(takes.Argument) + "'"), std::string::npos)
                << refused[0].Message;
            EXPECT_NE(refused[0].Message.find("give it aim.origin"), std::string::npos) << refused[0].Message;
        }
    for (const TakesAHeldPoint& takes : kTakeAHeldPoint)
    {
        const std::vector<AbilityDiagnostic> accepted =
            DiagnosticsOf(scene.Entities(), takes.Op, R"({ "port": "aim.origin" })");
        EXPECT_TRUE(accepted.empty()) << takes.Operation << ": " << accepted.front().Message;
    }
}

TEST(AbilityAimStart, TheArgumentsItIsRefusedInAreTheOnesTheVocabularyMarks)
{
    Shooting scene(Runs::AsTheAuthority, kGunLength);
    std::vector<std::string> marked;
    const auto collect = [&](const auto& catalog) {
        for (const auto id : catalog.Live())
            for (const DataFieldSchema& argument : catalog.Get(id)->Arguments.Children)
                if (UnwrapDataField(argument).HeldPoint)
                    marked.push_back(catalog.Get(id)->Name + " " + argument.Key);
    };
    collect(*FindVerbRegistry(scene.Entities()));
    collect(*FindAuthoredQueryRegistry(scene.Entities()));
    std::vector<std::string> expected;
    for (const TakesAHeldPoint& takes : kTakeAHeldPoint)
        expected.push_back(std::string(takes.Operation) + " " + std::string(takes.Argument));
    std::ranges::sort(marked);
    std::ranges::sort(expected);
    EXPECT_EQ(marked, expected);
}

TEST(AbilityAimStart, ACueAtItIsWhereTheGunIsOnBothSidesOfADoorway)
{
    for (const std::uint32_t directions : { DockDirectionBoth, DockDirectionAToB })
        for (const float eyeAhead : { kGunLength, -kGunLength })
        {
            SCOPED_TRACE(eyeAhead);
            Shooting scene(Runs::AsTheAuthority, eyeAhead, directions);
            WalkThroughShooting(scene, [&](float middlePastTheDoor) {
                SCOPED_TRACE(middlePastTheDoor);
                const float gunPastTheDoor = middlePastTheDoor + eyeAhead;
                ExpectAt(scene.LastCue("cue.flash"), gunPastTheDoor > 0.0f
                                                         ? scene.HallDoor.TransformPoint(kOut * gunPastTheDoor)
                                                         : scene.RoomDoor.TransformPoint(kIn * gunPastTheDoor));
                ExpectAt(scene.LastCue("cue.eye"),
                         scene.ShooterPose().TransformPoint(Vec3d::Forward() * eyeAhead));
                ExpectAt(scene.LastCue("cue.impact"),
                         scene.HallDoor.TransformPoint(kOut * OpeningsInWalls::kTargetFace));
            });
        }
}

TEST(AbilityAimStart, TheOwnersGuessAndTheAuthoritysCueAreOneOccurrenceAtOnePlace)
{
    for (const std::uint32_t directions : { DockDirectionBoth, DockDirectionAToB })
        for (const float eyeAhead : { kGunLength, -kGunLength })
        {
            SCOPED_TRACE(eyeAhead);
            std::vector<AbilityCueEntry> made[2];
            for (const Runs runs : { Runs::AsTheAuthority, Runs::AsTheOwner })
            {
                Shooting scene(runs, eyeAhead, directions);
                WalkThroughShooting(scene, [&](float middlePastTheDoor) {
                    for (const std::string_view cue : { "cue.flash", "cue.impact" })
                    {
                        const std::optional<AbilityCueEntry> entry = scene.LastCue(cue);
                        ASSERT_TRUE(entry.has_value()) << cue << " at " << middlePastTheDoor;
                        made[static_cast<std::size_t>(runs)].push_back(*entry);
                    }
                });
            }
            ASSERT_EQ(made[0].size(), made[1].size());
            for (std::size_t index = 0; index < made[0].size(); ++index)
            {
                EXPECT_EQ(AbilityCueOccurrence(made[0][index]), AbilityCueOccurrence(made[1][index]));
                EXPECT_EQ(std::memcmp(&made[0][index].Point, &made[1][index].Point, sizeof(Vec3d)), 0);
            }
        }
}

// The entity it struck may have no name on the wire, so an entry that held it would not match the owner's guess.
TEST(AbilityAimStart, AnImpactHasTheNormalOfWhatItStruckAndNamesNoTarget)
{
    for (const Runs runs : { Runs::AsTheAuthority, Runs::AsTheOwner })
    {
        SCOPED_TRACE(runs == Runs::AsTheOwner ? "as the owner" : "as the authority");
        Shooting scene(runs, kGunLength);
        scene.FaceTheDoorFrom(0.5f);
        scene.Shoot();
        const std::optional<AbilityCueEntry> impact = scene.LastCue("cue.impact");
        ASSERT_TRUE(impact.has_value());
        EXPECT_LT((impact->Normal - scene.HallDoor.Rotation.RotateVector(kIn)).Magnitude(), 1.0e-3f) << impact->Normal;
        EXPECT_FALSE(impact->Target.IsValid());
    }
}

namespace
{
// The way the same shooter falls once they have gone through.
GravityFrame FrameOfOneGoneThrough(const OpeningPair& door)
{
    Shooting through(Runs::AsTheAuthority, kGunLength, DockDirectionBoth, door);
    through.Entities().AddComponent<GravityFrame>(through.Shooter, GravityFrame{});
    through.FaceTheDoorFrom(0.0f);
    through.GoThrough(DockSide::A);
    return GravityFrameOf(through.Entities(), through.Shooter);
}
} // namespace

TEST(AbilityAimStart, WhatIsShownThereFallsTheWayOfTheSideItIsOn)
{
    int fallsAnotherWayThere = 0;
    for (const OpeningPair& door : EveryPairOfOpenings())
        for (const Runs runs : { Runs::AsTheAuthority, Runs::AsTheOwner })
        {
            SCOPED_TRACE(door.Name + (runs == Runs::AsTheOwner ? ", as the owner" : ", as the authority"));
            Shooting scene(runs, kGunLength, DockDirectionBoth, door);
            scene.Entities().AddComponent<GravityFrame>(scene.Shooter, GravityFrame{});
            const auto expectFalls = [&](const GravityFrame& atTheMuzzle, const GravityFrame& atTheEye) {
                scene.AbilityTick(InputEdgeKind::Press);
                const AbilityPulseCues pulse = scene.LastPulse();
                const std::optional<AbilityCueEntry> flash = scene.LastCue("cue.flash");
                const std::optional<AbilityCueEntry> eye = scene.LastCue("cue.eye");
                ASSERT_TRUE(flash && eye);
                EXPECT_TRUE(FallAlike(flash->GravityFrame, atTheMuzzle));
                EXPECT_TRUE(FallAlike(pulse.Cues[0].Place.GravityFrame, atTheMuzzle));
                EXPECT_TRUE(FallAlike(eye->GravityFrame, atTheEye));
                EXPECT_TRUE(FallAlike(pulse.Cues[1].Place.GravityFrame, atTheEye));
                scene.AbilityTick(InputEdgeKind::Release);
                scene.AbilityTick(std::nullopt);
                scene.AbilityTick(std::nullopt);
            };
            const GravityFrame here = GravityFrameOf(scene.Entities(), scene.Shooter);
            scene.FaceTheDoorFrom(kGunLength + 0.3f);
            expectFalls(here, here);

            scene.FaceTheDoorFrom(kGunLength - 0.3f);
            const GravityFrame there = FrameOfOneGoneThrough(door);
            fallsAnotherWayThere += FallAlike(here, there) ? 0 : 1;
            expectFalls(there, here);
        }
    EXPECT_GT(fallsAnotherWayThere, 0);
}

// Each impact, its pulse's and one at a copy of its point.
void ExpectImpactsFall(Shooting& scene, const std::function<bool(const GravityFrame&)>& asExpected)
{
    scene.AbilityTick(InputEdgeKind::Press);
    const std::optional<AbilityCueEntry> impact = scene.LastCue("cue.impact");
    const std::optional<AbilityCueEntry> atCopy = scene.LastCue("cue.at_copy");
    ASSERT_TRUE(impact && atCopy);
    EXPECT_TRUE(asExpected(impact->GravityFrame)) << impact->GravityFrame.Rotation;
    EXPECT_TRUE(asExpected(atCopy->GravityFrame)) << atCopy->GravityFrame.Rotation;
    const AbilityPulseCue pulse = scene.LastPulse().Cues[2];
    ASSERT_EQ(pulse.Given, 1u);
    EXPECT_TRUE(asExpected(pulse.Place.GravityFrame)) << pulse.Place.GravityFrame.Rotation;
}

// The end of the gun is past the opening already, or the ray goes through it.
TEST(AbilityAimStart, AnImpactPastAnOpeningFallsTheWayOfTheSideItIsOn)
{
    for (const OpeningPair& door : EveryPairOfOpenings())
    {
        const GravityFrame there = FrameOfOneGoneThrough(door);
        for (const Runs runs : { Runs::AsTheAuthority, Runs::AsTheOwner })
            for (const float eyeShortOfTheDoor : { -0.3f, 0.3f })
            {
                SCOPED_TRACE(door.Name + (runs == Runs::AsTheOwner ? ", as the owner " : ", as the authority ")
                             + std::to_string(eyeShortOfTheDoor));
                Shooting scene(runs, kGunLength, DockDirectionBoth, door);
                scene.Entities().AddComponent<GravityFrame>(scene.Shooter, GravityFrame{});
                scene.FaceTheDoorFrom(kGunLength + eyeShortOfTheDoor);
                ExpectImpactsFall(scene, [&](const GravityFrame& falls) { return FallAlike(falls, there); });
            }
    }
}

TEST(AbilityAimStart, AnImpactOnTheActorsOwnSideFallsAsTheyDoToTheBit)
{
    for (const Quatf& ground : { Quatf::Identity(), Turned(180.0f, 0.0f), Turned(37.0f, 71.0f) })
    {
        SCOPED_TRACE(ground);
        Shooting scene(Runs::AsTheAuthority, kGunLength, DockDirectionBoth,
                       { "", Quatf::Identity(), Turned(90.0f, 0.0f), LinkGravity::Carried });
        scene.Entities().AddComponent<GravityFrame>(scene.Shooter, GravityFrame{});
        ASSERT_TRUE(SetGravityFrame(scene.Entities(), scene.Shooter, ground, { "test" }));
        const GravityFrame held = GravityFrameOf(scene.Entities(), scene.Shooter);
        scene.Stand(scene.RoomDoor, 1.0f);
        ExpectImpactsFall(scene, [&](const GravityFrame& falls) { return SameFrameBytes(falls, held); });
    }
}

TEST(AbilityAimStart, WithNoOpeningBetweenItIsTheAimsOriginToTheBit)
{
    const auto isTheOrigin = [](Shooting& scene) {
        scene.Shoot();
        const std::optional<AbilityCueEntry> flash = scene.LastCue("cue.flash");
        const std::optional<AbilityCueEntry> eye = scene.LastCue("cue.eye");
        ASSERT_TRUE(flash && eye);
        EXPECT_EQ(std::memcmp(&flash->Point, &eye->Point, sizeof(Vec3d)), 0);
    };
    {
        SCOPED_TRACE("no link in the world");
        Shooting scene(Runs::AsTheAuthority, kGunLength);
        scene.FaceTheDoorFrom(0.5f);
        scene.Entities().DestroyEntity(scene.Door().Link);
        scene.Zones.Resolve();
        ASSERT_TRUE(scene.Zones.Links().Active().empty());
        isTheOrigin(scene);
    }
    {
        SCOPED_TRACE("a link out of reach");
        Shooting scene(Runs::AsTheAuthority, kGunLength);
        scene.FaceTheDoorFrom(4.0f);
        isTheOrigin(scene);
    }
    {
        SCOPED_TRACE("a host that finds nothing past an opening");
        Shooting scene(Runs::AsTheAuthority, kGunLength);
        scene.Host.FindHeldPoint = {};
        scene.FaceTheDoorFrom(0.5f);
        isTheOrigin(scene);
    }
}
