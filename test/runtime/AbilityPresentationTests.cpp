// What abilities do, presented: discrete cues from the actor's log once each, a
// record's pulses as one occurrence, a phase's present entries held while it
// lasts, and a short activation shown through its linger -- only ever through
// cosmetic operations.

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityPresentationSystem.h>
#include <abilities/CuePresentationData.h>
#include <abilities/CuePresentationLibrary.h>
#include <app/EngineVocabulary.h>
#include <app/EngineVocabularyBindings.h>
#include <attach/Attachment.h>
#include <audio/AudioVerbs.h>
#include <camera/CameraFovScale.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <controller/LookOrientation.h>
#include <core/assets/AssetStoreTable.h>
#include <core/json/JsonParser.h>
#include <ecs/Query.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <input/InputActionVocabulary.h>
#include <math/MathSchemas.h>
#include <particles/ParticleRuntime.h>
#include <physics/PhysicsWorld.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PresentedWith.h>
#include <render/StaticMeshComponent.h>
#include <time/ActorTimeSystem.h>
#include <time/SimClock.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include "../support/TurnedUps.h"

#include "CountedPathStore.h"
#include "ParticleTestContent.h"

#include <memory>
#include <string>
#include <utility>

namespace
{
constexpr double kTickSeconds = 1.0 / 60.0;
constexpr std::uint8_t kFire = 0;

struct Shown
{
    std::vector<std::pair<std::int64_t, float>> Calls;
    std::vector<std::optional<GravityFrame>> GravityFrames;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        std::int64_t count = 0;
        AuthoredVectorValue where;
        (void)invocation.Arguments->TryGetInt(1, count);
        (void)invocation.Arguments->TryGetVector(0, where);
        Calls.emplace_back(count, static_cast<float>(where.Components[0]));
        GravityFrames.push_back(invocation.GravityFrame != nullptr ? std::optional(*invocation.GravityFrame) : std::nullopt);
        return VerbAdmission::Accepted;
    }
};

struct Glow
{
    int Held = 0;
    int Acquired = 0;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        Held += invocation.Step == LeaseStep::Acquire ? 1 : -1;
        Acquired += invocation.Step == LeaseStep::Acquire ? 1 : 0;
        return VerbAdmission::Accepted;
    }
};

// A lease that updates: what it was acquired and updated with.
struct Reach
{
    int Acquired = 0;
    int Updated = 0;
    int Released = 0;
    float X = 0.0f;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        if (invocation.Step == LeaseStep::Release)
        {
            ++Released;
            return VerbAdmission::Accepted;
        }
        ++(invocation.Step == LeaseStep::Update ? Updated : Acquired);
        AuthoredVectorValue where;
        if (invocation.Arguments->TryGetVector(0, where))
            X = static_cast<float>(where.Components[0]);
        return VerbAdmission::Accepted;
    }
};

class AbilityPresentation : public ::testing::Test
{
protected:
    AbilityPresentation()
    {
        RegisterAbilityKit(Entities);
        ComponentStorageTraits<LocalTransform>::Register(Entities);
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<PresentedWith>();
        Entities.RegisterComponent<AttachmentSet>();
        Entities.RegisterComponent<Attachment>();
        InstallAttachments(Entities, nullptr);
        PropMesh = Meshes.Add("asset://meshes/prop.smesh");
        (void)Materials.Register("asset://materials/prop.smat", Material{});
        AssetStoreTable stores;
        stores.Add(AssetType::StaticMesh, AssetArity::Single, Meshes);
        stores.Add(AssetType::Material, AssetArity::Single, Materials);
        stores.Add(AssetType::Material, AssetArity::List, MaterialSets);
        Entities.SetResource(stores);
        Entities.RegisterComponent<LookOrientation>();
        Entities.RegisterComponent<GravityFrame>();
        Entities.RegisterComponent<InputActionSourceRef>();
        InstallAuthoredVocabulary(Entities);
        GameplayTagRegistry& tags = Entities.GetResource<GameplayTagRegistry>();
        for (const char* name : { "cue.shot", "cue.muzzle", "cue.glow", "cue.reach" })
            (void)tags.RegisterTag(name);
        {
            VerbRegistrationScope verbs(*FindVerbRegistry(Entities), "test");
            VerbDefinition show;
            show.Name = "test.show";
            show.Scope = AuthoredScope::Cosmetic;
            show.Prediction = AuthoredPrediction::Presentation;
            DataFieldSchema where = MakeDataField(DataFieldKind::Vector, "where", "Where");
            where.VectorLength = 3;
            where.Required = false;
            DataFieldSchema count = MakeDataField(DataFieldKind::Int, "count", "Count");
            count.Required = false;
            count.Default = std::int64_t{ 0 };
            show.Arguments.Children = { std::move(where), std::move(count) };
            (void)verbs.Declare(std::move(show));
            VerbDefinition glow;
            glow.Name = "test.glow";
            glow.Kind = VerbKind::Lease;
            glow.Scope = AuthoredScope::Cosmetic;
            glow.Prediction = AuthoredPrediction::Presentation;
            (void)verbs.Declare(std::move(glow));
            VerbDefinition reach;
            reach.Name = "test.reach";
            reach.Kind = VerbKind::Lease;
            reach.Updates = true;
            reach.Scope = AuthoredScope::Cosmetic;
            reach.Prediction = AuthoredPrediction::Presentation;
            DataFieldSchema to = MakeDataField(DataFieldKind::Vector, "where", "Where");
            to.VectorLength = 3;
            to.Required = false;
            reach.Arguments.Children = { std::move(to) };
            (void)verbs.Declare(std::move(reach));
            EXPECT_TRUE(verbs.Commit());
        }
        EXPECT_TRUE(InstallEngineVocabulary(Entities));
        Actions.Rebuild(std::vector<InputActionDefinition>{ { .Name = "Input.PrimaryFire" } });
        Entities.SetResource(InputActionVocabulary{ &Actions, 1 });
        Entities.AddResource<InputActionState>().Configure(1);

        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Entities));
        Verbs->SetWorld(&Entities);
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(Entities));
        Bindings = std::make_unique<EngineVocabularyBindings>(Entities, Clock, *Verbs);
        Tokens.push_back(Verbs->Bind(Verbs->Registry().Find("test.show"), Showings));
        Tokens.push_back(Verbs->Bind(Verbs->Registry().Find("test.glow"), Glows));
        Tokens.push_back(Verbs->Bind(Verbs->Registry().Find("test.reach"), Reaches));
        Host = AbilityHost{ .Verbs = Verbs.get(), .Queries = Queries.get() };
        Presenter = std::make_unique<AbilityPresentationSystem>(Verbs.get());

        Present(R"({ "cues": [
            { "key": "k_shot", "cue": "cue.shot",
              "once": [ { "verb": "test.show", "arguments": { "where": { "port": "point" } } } ] },
            { "key": "k_muzzle", "cue": "cue.muzzle",
              "once": [ { "verb": "test.show", "arguments": { "count": { "port": "count" } } } ] },
            { "key": "k_glow", "cue": "cue.glow", "sustain": [ { "lease": "test.glow" } ] } ] })");

        Actor = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(
            Actor, LocalTransform{ Transform3f{ Vec3d(4.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        Entities.AddComponent<LookOrientation>(Actor, LookOrientation{});
        Entities.AddComponent<InputActionSourceRef>(Actor, InputActionSourceRef{});
        Entities.AddComponent<AbilityGrants>(Actor, AbilityGrants{});
    }

    std::vector<std::string> Present(std::string_view json, std::string_view path = "asset://cues/test.sdata")
    {
        CuePresentationDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<std::string> errors;
        EXPECT_TRUE(CompileCuePresentation(*JsonParse(json), declaration, dependencies, errors));
        Entities.GetResource<CuePresentationLibrary>().Declare(path, declaration, Entities, errors);
        return errors;
    }

    static AbilityDeclaration Declared(std::string_view json)
    {
        AbilityDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<AbilityDiagnostic> diagnostics;
        EXPECT_TRUE(CompileAbilityDeclaration(*JsonParse(json), declaration, dependencies, diagnostics))
            << diagnostics.front().Message;
        return declaration;
    }

    void Grant(std::string_view json) { Grant(Declared(json)); }

    void Grant(const AbilityDeclaration& declaration)
    {
        std::vector<AbilityDiagnostic> diagnostics;
        AbilityDefinition definition;
        ASSERT_TRUE(ResolveAbilityDeclaration(declaration, "asset://abilities/a.sdata",
                                              MakeAbilityResolveEnvironment(Entities), definition, diagnostics))
            << diagnostics.front().Message;
        const AbilityId ability =
            Entities.GetResource<AbilityRegistry>().Define("asset://abilities/a.sdata", std::move(definition));
        const std::uint16_t entry = Entities.GetResource<AbilityGrantEntries>().Intern({ "g", ability, {} });
        (void)GrantAbility(Entities, Actor, ability, AbilityGrantKind::Authored, entry);
    }

    // One tick: input, the clock, the ability pass and, unless asked not to, presentation.
    void Step(std::vector<InputActionEdge> edges = {}, bool present = true)
    {
        InputActionState& state = Entities.GetResource<InputActionState>();
        std::span<InputActionValue> values = state.BeginTick(Now);
        for (const InputActionEdge& edge : edges)
        {
            Held = edge.Kind == InputEdgeKind::Press;
            (void)state.TickEdgeStorage().Append(edge);
        }
        values[0].Flags = Held ? InputActionFlags::Held : InputActionFlags::None;
        AdvanceActorTime(Entities, Now);
        RunAbilityPass(Entities, Host, FixedSimTime{ .DeltaSeconds = kTickSeconds, .TickIndex = Now }, nullptr,
                       Settings);
        if (present)
            Presenter->Present(Entities, Now);
        ++Now;
    }

    void Steps(int count, bool present = true)
    {
        for (int i = 0; i < count; ++i)
            Step({}, present);
    }

    // Before the World, which releases what its entities hold into them as it goes.
    CountedPathStore Meshes{ AssetType::StaticMesh };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    std::uint64_t PropMesh = 0;
    World Entities;
    InputActionRegistry Actions;
    FixedSimulationLoop Clock{ kTickSeconds };
    std::unique_ptr<VerbDispatcher> Verbs;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    std::unique_ptr<EngineVocabularyBindings> Bindings;
    std::vector<VerbBindingToken> Tokens;
    Shown Showings;
    Glow Glows;
    Reach Reaches;
    AbilityHost Host;
    AbilitySettings Settings;
    std::unique_ptr<AbilityPresentationSystem> Presenter;
    EntityId Actor;
    std::uint64_t Now = 0;
    bool Held = false;
};

constexpr std::string_view kShot = R"({
    "input_default": { "action": "Input.PrimaryFire" },
    "phases": [ { "key": "p_fire", "enter": [ { "key": "o_shot", "op": "cue", "cue": "cue.shot",
                                                 "at": { "port": "aim.origin" } } ],
                  "then": [ { "key": "t_end", "to": "end" } ] } ] })";

constexpr std::string_view kAutomatic = R"({
    "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
    "phases": [ { "key": "p_fire", "while": { "every": 2, "ops": [ { "key": "o_muzzle", "op": "cue", "cue": "cue.muzzle" } ] },
                  "then": [ { "key": "t_stop", "on": "release", "to": "end" } ] } ] })";

// Held while the trigger is, striking where the actor aims from every other tick.
constexpr std::string_view kReaching = R"({
    "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
    "phases": [ { "key": "p_on", "present": [ { "key": "pr_reach", "cue": "cue.reach" } ],
                  "while": { "every": 2, "ops": [ { "key": "o_hit", "op": "cue", "cue": "cue.muzzle",
                                                    "at": { "port": "aim.origin" } } ] },
                  "then": [ { "key": "t_off", "on": "release", "to": "end" } ] } ] })";

constexpr std::string_view kGlowing = R"({
    "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
    "phases": [ { "key": "p_on", "present": [ { "key": "pr_glow", "cue": "cue.glow" } ],
                  "then": [ { "key": "t_off", "on": "release", "to": "end" } ] } ] })";
}

TEST_F(AbilityPresentation, ADiscreteCueIsLoggedAndPresentedOnce)
{
    Grant(kShot);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    const AbilityCueLog& log = *static_cast<const World&>(Entities).TryGet<AbilityCueLog>(Actor);
    ASSERT_EQ(log.Entries[1].Seq, 1u);
    EXPECT_EQ(log.Entries[1].Cue, Entities.GetResource<GameplayTagRegistry>().FindTag("cue.shot"));
    ASSERT_EQ(Showings.Calls.size(), 1u);
    EXPECT_FLOAT_EQ(Showings.Calls.front().second, 4.0f) << "at the aim's origin";
    Steps(5);
    EXPECT_EQ(Showings.Calls.size(), 1u) << "once";
}

TEST_F(AbilityPresentation, AnImpactIsPresentedByWhatItStruck)
{
    GameplayTagRegistry& tags = Entities.GetResource<GameplayTagRegistry>();
    const GameplayTagId impact = *tags.RegisterTag("cue.impact");
    PhysicsWorld physics;
    BodyDesc plate;
    plate.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
    plate.Motion = BodyMotion::Static;
    plate.Layer = CollisionLayer::Static;
    plate.SurfaceKind = *tags.RegisterTag("Surface.Metal");
    (void)physics.AddBody(plate);
    Presenter->SetPhysics(&physics);
    EXPECT_TRUE(Present(R"({ "cues": [ { "key": "k_impact", "cue": "cue.impact", "by_surface": [
        { "surface": "Surface.Metal", "once": [ { "verb": "test.show", "arguments": { "count": { "const": 7 } } } ] },
        { "once": [ { "verb": "test.show", "arguments": { "count": { "const": 8 } } } ] } ] } ] })",
                        "asset://cues/impact.sdata")
                    .empty());
    Step();
    for (const float height : { 1.0f, 30.0f })
        AppendSourcedCue(Entities, Actor, 1, Actor, {},
                         AbilityCueEntry{ .Cue = impact, .Tick = Now, .Point = Vec3d(0.0f, height, 0.0f),
                                          .Normal = Vec3d::Up(), .Target = {} });
    Step();
    ASSERT_EQ(Showings.Calls.size(), 2u);
    EXPECT_EQ(Showings.Calls[0].first, 7) << "on the plate";
    EXPECT_EQ(Showings.Calls[1].first, 8) << "on nothing";
}

// The actor turns over after the tick of the cue and before it is presented.
TEST_F(AbilityPresentation, ACueFallsAsWhatMadeItDidWhenItWasMade)
{
    const Quatf onTheFloor = Quatf::Identity();
    const GravityFrame ceiling = GravityFrameTurnedBy(TurnedByDegrees(180.0f, 0.0f, 0.0f));
    Entities.AddComponent<GravityFrame>(Actor, ceiling);
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const GameplayTagId shot = Entities.GetResource<GameplayTagRegistry>().FindTag("cue.shot");
    Grant(kShot);
    Step();
    AppendSourcedCue(Entities, Actor, 1, Actor, wall, AbilityCueEntry{ .Cue = shot, .Tick = Now, .Target = {} });
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } }, false);
    ASSERT_TRUE(SetGravityFrame(Entities, Actor, onTheFloor, { "test" }));
    Step();
    ASSERT_EQ(Showings.GravityFrames.size(), 2u);
    ASSERT_TRUE(Showings.GravityFrames[0].has_value() && Showings.GravityFrames[1].has_value());
    EXPECT_TRUE(SameFrameBytes(*Showings.GravityFrames[0], wall)) << "a shot's impact, as the shot fell";
    EXPECT_TRUE(SameFrameBytes(*Showings.GravityFrames[1], ceiling)) << "the ability's own, as the actor fell";
}

// The actor turns over after the tick of the pulse and before it is presented.
TEST_F(AbilityPresentation, APulseFallsAsTheActorDidWhenItWasMade)
{
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    Entities.AddComponent<GravityFrame>(Actor, wall);
    Grant(kAutomatic);
    Step({ { kFire, InputEdgeKind::Press } });
    Steps(2, false);
    ASSERT_TRUE(SetGravityFrame(Entities, Actor, Quatf::Identity(), { "test" }));
    Step();
    Step();
    ASSERT_EQ(Showings.GravityFrames.size(), 2u);
    ASSERT_TRUE(Showings.GravityFrames[0].has_value() && Showings.GravityFrames[1].has_value());
    EXPECT_TRUE(SameFrameBytes(*Showings.GravityFrames[0], wall)) << "on tick 2, on the wall";
    EXPECT_TRUE(SameFrameBytes(*Showings.GravityFrames[1], GravityFrame{})) << "on tick 4, back on the floor";
}

// As attaching a mesh to an actor that carries none does: it moves to another chunk, and another takes its place.
TEST_F(AbilityPresentation, EveryCueIsShownOnceThoughShowingTheFirstMovesItsActorInMemory)
{
    struct MovesItsActor
    {
        World& Entities;
        EntityId Actor;
        std::vector<float> Places;

        VerbAdmission Invoke(const VerbInvocation& invocation)
        {
            AuthoredVectorValue where;
            (void)invocation.Arguments->TryGetVector(0, where);
            Places.push_back(static_cast<float>(where.Components[0]));
            if (!Entities.HasComponent<AttachmentSet>(Actor))
                Entities.AddComponent<AttachmentSet>(Actor);
            return VerbAdmission::Accepted;
        }
    } moves{ Entities, Actor, {} };
    // What was the actor's row is then another's, with a log of its own.
    const EntityId behind = Entities.CreateEntity();
    Entities.AddComponent<LocalTransform>(behind, LocalTransform{});
    Entities.AddComponent<LookOrientation>(behind, LookOrientation{});
    Entities.AddComponent<InputActionSourceRef>(behind, InputActionSourceRef{});
    Entities.AddComponent<AbilityGrants>(behind, AbilityGrants{});
    Step();
    const VerbBindingToken moving = Verbs->Bind(Verbs->Registry().Find("test.show"), moves);

    const GameplayTagId shot = Entities.GetResource<GameplayTagRegistry>().FindTag("cue.shot");
    for (const float place : { 1.0f, 2.0f, 3.0f })
        AppendSourcedCue(Entities, Actor, 1, Actor, {},
                         AbilityCueEntry{ .Cue = shot, .Tick = Now, .Point = Vec3d(place, 0.0f, 0.0f), .Target = {} });
    Steps(3);
    EXPECT_EQ(moves.Places, (std::vector<float>{ 1.0f, 2.0f, 3.0f }));
}

TEST_F(AbilityPresentation, AnActorThatDoesNothingIsNotWrittenToFollowIt)
{
    Grant(kShot);
    Query<Changed<AbilityPresentationState>> written(Entities);
    const auto isWrittenBy = [&](std::vector<InputActionEdge> edges) {
        const std::uint32_t before = Entities.CurrentFrame();
        Entities.AdvanceFrame();
        Step(std::move(edges));
        bool any = false;
        written.ForEachChunk([&](auto&) { any = true; }, before);
        return any;
    };
    EXPECT_TRUE(isWrittenBy({})) << "seen for the first time";
    EXPECT_FALSE(isWrittenBy({}));
    EXPECT_TRUE(isWrittenBy({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } }));
    for (std::uint32_t tick = 0; tick <= Settings.LingerTicks; ++tick)
        Step();
    ASSERT_EQ(AbilityRecordsOf(Entities, Actor)[0].State, AbilityRecordState::Free);
    EXPECT_FALSE(isWrittenBy({})) << "all of it shown and gone";
    const GameplayTagId shot = Entities.GetResource<GameplayTagRegistry>().FindTag("cue.shot");
    AppendSourcedCue(Entities, Actor, 1, Actor, {}, AbilityCueEntry{ .Cue = shot, .Tick = Now, .Target = {} });
    EXPECT_TRUE(isWrittenBy({})) << "a cue it made while it did nothing";
    EXPECT_EQ(Showings.Calls.size(), 2u);
}

// As a snapshot takes away a record whose linger was lost: nothing new comes with it.
TEST_F(AbilityPresentation, WhatARecordHeldIsLetGoWhenTheActorsLastRecordGoes)
{
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    ASSERT_EQ(Glows.Held, 1);
    const AbilityRecord gone = AbilityRecordsOf(Entities, Actor)[0];
    AbilityActivations& activations = Entities.GetResource<AbilityActivations>();
    activations.Free(*Entities.TryGet<ActiveAbilities>(Actor), 0);
    Presenter->Present(Entities, Now);
    EXPECT_EQ(Glows.Held, 0);
    const AbilityPresentationState& state = *std::as_const(Entities).TryGet<AbilityPresentationState>(Actor);
    EXPECT_EQ(state.Records[0].Activation, 0u);
    EXPECT_EQ(state.Departed[0].Activation, gone.Identity) << "kept, in case the wire brings it back";
}

TEST_F(AbilityPresentation, PulsesSinceTheLastLookAreOneOccurrenceWithTheirCount)
{
    Grant(kAutomatic);
    Step({ { kFire, InputEdgeKind::Press } });
    Steps(7, false);
    Step();
    ASSERT_EQ(Showings.Calls.size(), 1u);
    EXPECT_EQ(Showings.Calls.front().first, 4) << "the pulses on ticks 2, 4, 6 and 8";
    Steps(2);
    ASSERT_EQ(Showings.Calls.size(), 2u);
    EXPECT_EQ(Showings.Calls.back().first, 1);
}

namespace
{
// Shots with `cues` cues in each pulse.
std::string PulseOf(std::size_t cues)
{
    std::string ops;
    for (std::size_t cue = 0; cue < cues; ++cue)
        ops += std::string(cue == 0 ? "" : ", ") + R"({ "key": "o_)" + std::to_string(cue)
             + R"(", "op": "cue", "cue": "cue.muzzle" })";
    return R"({ "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
        "phases": [ { "key": "p_fire", "name": "Fire", "while": { "every": 1, "ops": [ )" + ops + R"( ] },
                      "then": [ { "key": "t_stop", "on": "release", "to": "end" } ] } ] })";
}
} // namespace

TEST_F(AbilityPresentation, APulseGivesUpToItsMostCuesAndOneMoreIsRefused)
{
    Grant(PulseOf(kAbilityPulseCueCapacity));
    Step();
    Step({ { kFire, InputEdgeKind::Press } });
    EXPECT_EQ(Showings.Calls.size(), kAbilityPulseCueCapacity);

    std::vector<AbilityDiagnostic> diagnostics;
    AbilityDefinition definition;
    EXPECT_FALSE(ResolveAbilityDeclaration(Declared(PulseOf(kAbilityPulseCueCapacity + 1)), "asset://abilities/b.sdata",
                                           MakeAbilityResolveEnvironment(Entities), definition, diagnostics));
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_EQ(diagnostics[0].Code, "capacity");
    EXPECT_EQ(diagnostics[0].ElementKey, "p_fire");
    EXPECT_EQ(diagnostics[0].Path, "$.data.phases[0].while.ops");
    EXPECT_EQ(diagnostics[0].Message,
              "'Fire' gives 5 cues in a pulse; limit 4. One cue can show any number of things at its place");
}

TEST_F(AbilityPresentation, ACueAtEachTargetIsShownOnceForEachAndIsNoneOfThePulsesMost)
{
    AbilityDeclaration most = Declared(PulseOf(kAbilityPulseCueCapacity + 1));
    most.Locals = Declared(R"({ "locals": [ { "key": "l_near", "type": "entities" } ],
        "phases": [ { "key": "p", "then": [ { "key": "t", "to": "end" } ] } ] })").Locals;
    most.Phases[0].While->Ops[1].Targets = "l_near";
    std::vector<AbilityDiagnostic> diagnostics;
    AbilityDefinition definition;
    EXPECT_TRUE(ResolveAbilityDeclaration(most, "asset://abilities/b.sdata", MakeAbilityResolveEnvironment(Entities),
                                          definition, diagnostics));

    Grant(R"({
        "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
        "locals": [ { "key": "l_near", "type": "entities" } ],
        "phases": [ { "key": "p_fire", "while": { "every": 1, "first": "after_interval", "ops": [
                        { "key": "o_muzzle", "op": "cue", "cue": "cue.muzzle", "targets": "l_near" } ] },
                      "then": [ { "key": "t_stop", "on": "release", "to": "end" } ] } ] })");
    Step({ { kFire, InputEdgeKind::Press } });
    AbilityRecordLocals& locals =
        Entities.GetResource<AbilityActivations>().Locals(*std::as_const(Entities).TryGet<ActiveAbilities>(Actor), 0);
    locals.Values[0].Set = true;
    locals.EntityCount = 3;
    for (std::size_t near = 0; near < 3; ++near)
        locals.Entities[near] = Entities.CreateEntity();
    Step();
    ASSERT_EQ(Showings.Calls.size(), 3u);
    for (const auto& [count, where] : Showings.Calls)
        EXPECT_EQ(count, 1);
}

// The ocarina: a prop shown for exactly as long as the phase that plays it,
// from content alone.
TEST_F(AbilityPresentation, APhaseHoldsAPropForExactlyAsLongAsItLasts)
{
    EXPECT_TRUE(Present(R"({ "cues": [ { "key": "k_prop", "cue": "cue.glow", "sustain": [
        { "lease": "presentation.attach", "arguments": { "target": { "port": "actor" }, "socket": { "const": "" },
          "mesh": { "asset": "asset://meshes/prop.smesh" }, "material": { "asset": "asset://materials/prop.smat" } } } ] } ] })",
                        "asset://cues/prop.sdata")
                    .empty());
    const auto worn = [&] {
        std::size_t count = 0;
        ForEachAttachment(Entities, Actor, [&](EntityId, const Attachment&) { ++count; });
        return count;
    };
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    EXPECT_EQ(worn(), 1u);
    EXPECT_GT(Meshes.Count(PropMesh), 0);
    Steps(5);
    EXPECT_EQ(worn(), 1u) << "held, not taken again every tick";
    Step({ { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(worn(), 0u) << "gone when the phase ended";
    EXPECT_EQ(Meshes.Count(PropMesh), 0);
}

TEST_F(AbilityPresentation, APresentEntryIsHeldWhileItsPhaseLasts)
{
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    EXPECT_EQ(Glows.Held, 1);
    Steps(5);
    EXPECT_EQ(Glows.Acquired, 1) << "taken once, not every tick";
    Step({ { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(Glows.Held, 0) << "let go when the phase ended";
}

// A held beam's end follows the last hit without starting again; a lease that
// declares no update keeps what it was acquired with until the phase changes.
TEST_F(AbilityPresentation, AHeldLeaseThatUpdatesFollowsWhatItReadsAndOneThatDoesNotIsLeftAlone)
{
    EXPECT_TRUE(Present(R"({ "cues": [ { "key": "k_reach", "cue": "cue.reach", "sustain": [
        { "lease": "test.reach", "arguments": { "where": { "port": "point" } } }, { "lease": "test.glow" } ] } ] })",
                        "asset://cues/reach.sdata")
                    .empty());
    Grant(kReaching);
    Step({ { kFire, InputEdgeKind::Press } });
    Steps(3);
    EXPECT_EQ(Reaches.Acquired, 1);
    EXPECT_NEAR(Reaches.X, 4.0f, 1.0e-4f) << "where the actor aims from";
    const int settled = Reaches.Updated;
    Steps(4);
    EXPECT_EQ(Reaches.Updated, settled) << "new pulses at the same point change nothing it reads";

    Entities.TryGet<LocalTransform>(Actor)->Value.Position = Vec3d(9.0f, 0.0f, 0.0f);
    Steps(3);
    EXPECT_EQ(Reaches.Acquired, 1) << "not taken again";
    EXPECT_EQ(Reaches.Updated, settled + 1);
    EXPECT_NEAR(Reaches.X, 9.0f, 1.0e-4f);
    EXPECT_EQ(Glows.Acquired, 1) << "a lease without an update step is never sent one";
    EXPECT_EQ(Glows.Held, 1);
    EXPECT_FALSE(Verbs->Registry().Get(Verbs->Registry().Find("vfx.attach"))->Updates)
        << "so a held particle effect keeps its acquire's arguments, as it always has";

    Step({ { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(Reaches.Released, 1);
    EXPECT_EQ(Glows.Held, 0);
}

TEST_F(AbilityPresentation, WhatALivePhaseHoldsIsKeptThoughNothingNewIsToBeShown)
{
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    for (std::uint64_t tick = 0; tick < 2 * kRefusedHoldRetryTicks; ++tick)
    {
        Step();
        ASSERT_EQ(Glows.Held, 1) << "after " << tick << " ticks";
    }
    EXPECT_EQ(Glows.Acquired, 1);
}

// As taking a mesh off an actor may: what is held goes with what it is on, and the row the actor leaves is another's.
TEST_F(AbilityPresentation, WhatIsShownOfAnActorStaysItsOwnThoughLettingGoMovesItInMemory)
{
    struct MovesItsWearer
    {
        World& Entities;
        EntityId Wearer;
        int Held = 0;

        VerbAdmission Invoke(const VerbInvocation& invocation)
        {
            if (invocation.Step == LeaseStep::Release)
            {
                --Held;
                Entities.AddComponent<AttachmentSet>(Wearer);
                return VerbAdmission::Accepted;
            }
            EntityId target;
            (void)invocation.Arguments->TryGetEntity(0, target);
            if (!Entities.IsAlive(target))
                return VerbAdmission::UnresolvedReference;
            ++Held;
            return VerbAdmission::Accepted;
        }
    } halo{ Entities, Actor };
    {
        VerbRegistrationScope verbs(*FindVerbRegistry(Entities), "halo");
        VerbDefinition definition;
        definition.Name = "test.halo";
        definition.Kind = VerbKind::Lease;
        definition.Scope = AuthoredScope::Cosmetic;
        definition.Prediction = AuthoredPrediction::Presentation;
        definition.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
        definition.HeldOn = 0;
        (void)verbs.Declare(std::move(definition));
        ASSERT_TRUE(verbs.Commit());
    }
    const VerbBindingToken worn = Verbs->Bind(Verbs->Registry().Find("test.halo"), halo);
    ASSERT_TRUE(Present(R"({ "cues": [ { "key": "k_halo", "cue": "cue.glow", "sustain": [
        { "lease": "test.halo", "arguments": { "target": { "port": "target" } } } ] } ] })", "asset://cues/halo.sdata")
                    .empty());
    const EntityId struck = Entities.CreateEntity();
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } }, false);
    AbilityActivations& activations = Entities.GetResource<AbilityActivations>();
    activations.Record(*std::as_const(Entities).TryGet<ActiveAbilities>(Actor), 0).PulseCues.Cues[0].Place.Target = struck;
    Steps(static_cast<int>(kAbilityCueWindowTicks) + 2);
    ASSERT_EQ(halo.Held, 1);

    // Not seen yet, and its one cue is too old to show then. Taken for one already followed, it would show it.
    const EntityId behind = Entities.CreateEntity();
    Entities.AddComponent<LocalTransform>(behind, LocalTransform{});
    Entities.AddComponent<LookOrientation>(behind, LookOrientation{});
    Entities.AddComponent<InputActionSourceRef>(behind, InputActionSourceRef{});
    Entities.AddComponent<AbilityGrants>(behind, AbilityGrants{});
    const GameplayTagId shot = Entities.GetResource<GameplayTagRegistry>().FindTag("cue.shot");
    AppendSourcedCue(Entities, behind, 1, behind, {}, AbilityCueEntry{ .Cue = shot, .Tick = 0, .Target = {} });
    Entities.DestroyEntity(struck);
    Step();
    EXPECT_EQ(halo.Held, 0);
    EXPECT_TRUE(Entities.HasComponent<AttachmentSet>(Actor));
    EXPECT_TRUE(Showings.Calls.empty());
}

TEST_F(AbilityPresentation, AShortActivationIsPresentedThroughItsLinger)
{
    Grant(R"({
        "input_default": { "action": "Input.PrimaryFire" },
        "phases": [ { "key": "p_burst", "while": { "every": 1, "first": "on_entry",
                                                   "ops": [ { "key": "o_muzzle", "op": "cue", "cue": "cue.muzzle" } ] },
                      "then": [ { "key": "t_end", "to": "end" } ] } ] })");
    Step();
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    ASSERT_EQ(Showings.Calls.size(), 1u) << "it began and ended on one tick, and its pulse still showed";
}

TEST_F(AbilityPresentation, AnActorSeenForTheFirstTimeShowsOnlyRecentCues)
{
    Grant(kShot);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } }, false);
    Steps(static_cast<int>(kAbilityCueWindowTicks) + 2, false);
    Step();
    EXPECT_TRUE(Showings.Calls.empty()) << "too old to show to someone who just arrived";
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(Showings.Calls.size(), 1u) << "and new ones show";
}

TEST_F(AbilityPresentation, ALogFarAlongItsSerialsPresentsItsNextCue)
{
    Grant(kShot);
    Entities.TryGet<AbilityCueLog>(Actor)->NextSeq = 0x9000;
    Step();
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(Showings.Calls.size(), 1u) << "first sight starts from where the log is, not from serial zero";
}

TEST_F(AbilityPresentation, AGameplayOperationIsNeverPartOfAPresentation)
{
    const std::vector<std::string> errors = Present(R"({ "cues": [
        { "key": "k_bad", "cue": "cue.shot", "once": [ { "verb": "effect.apply", "arguments": {
            "target": { "port": "actor" }, "effect": { "data": "asset://effects/hurt.sdata" } } } ] } ] })",
                                                  "asset://cues/bad.sdata");
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("scope_mismatch"), std::string::npos) << errors.front();
}

TEST_F(AbilityPresentation, ACueMayPresentAnimationOnTheActor)
{
    (void)Entities.GetResource<GameplayTagRegistry>().RegisterTag("anim.intent.flinch");
    const std::vector<std::string> errors = Present(R"({ "cues": [
        { "key": "k_flinch", "cue": "cue.shot", "once": [ { "verb": "anim.present", "arguments": {
            "target": { "port": "actor" }, "intent": { "tag": "anim.intent.flinch" },
            "lifetime": { "const": "fixed" }, "ticks": { "const": 12 } } } ] } ] })",
                                                  "asset://cues/flinch.sdata");
    EXPECT_TRUE(errors.empty()) << errors.front();
}

TEST_F(AbilityPresentation, AudioWithNoDeviceIsUnavailable)
{
    Present(R"({ "cues": [ { "key": "k_bang", "cue": "cue.shot",
        "once": [ { "verb": "audio.play", "arguments": { "sound": { "data": "asset://sounds/bang.sdata" } } } ] } ] })",
            "asset://cues/audio.sdata");
    Grant(kShot);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(Showings.Calls.size(), 1u) << "the other presentations still ran";
}

TEST_F(AbilityPresentation, ACueSpawnsParticlesWhereItHappened)
{
    DataAssetCache effects;
    (void)effects.Register("asset://fx/impact.sdata", std::string(kParticleEffectType),
                           ParticleTestContent::Compile(
                               R"({ "emitters": [ { "bursts": [ { "count": 6 } ], "lifetime": [1, 1] } ] })"));
    Verbs->SetDataAssets(&effects);
    ParticleRuntime& particles = Entities.AddResource<ParticleRuntime>(ParticleLimits{ .Particles = 64 });
    const std::vector<std::string> errors = Present(R"({ "cues": [ { "key": "k_impact", "cue": "cue.shot",
        "once": [ { "verb": "vfx.emit", "arguments": { "effect": { "data": "asset://fx/impact.sdata" },
            "point": { "port": "point" }, "normal": { "port": "normal" }, "seed": { "port": "seed" } } } ] } ] })",
                                                  "asset://cues/impact.sdata");
    ASSERT_TRUE(errors.empty()) << errors.front();
    Grant(kShot);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(particles.PendingRequests(), 1u) << "the cue queued one spawn";
    particles.Update(effects, 0.0);
    ASSERT_EQ(particles.Started().size(), 1u);
    EXPECT_FLOAT_EQ(particles.Find(particles.Started()[0])->Frame.Origin.X, 4.0f) << "at the cue's point";
    EXPECT_EQ(particles.LiveParticles(), 6u);
    Steps(5);
    EXPECT_EQ(particles.PendingRequests(), 0u) << "once";
    particles.Clear();
    Verbs->SetDataAssets(nullptr);
}

TEST_F(AbilityPresentation, ACueThatStruckNothingIsPresentedAsOneThatNamesNoTarget)
{
    CameraFovScaleState& views = Entities.AddResource<CameraFovScaleState>();
    const std::vector<std::string> errors = Present(R"({ "cues": [ { "key": "k_wide", "cue": "cue.glow",
        "sustain": [ { "lease": "camera.fov_scale.hold", "arguments": { "scale": { "const": 1.5 },
            "subject": { "port": "target" } } } ] } ] })",
                                                  "asset://cues/wide.sdata");
    ASSERT_TRUE(errors.empty()) << errors.front();
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    EXPECT_EQ(views.Count(), 1u);
}

// A sustained entry holds an effect on its actor for exactly as long as the
// phase presents it, and lets it go by its release policy.
TEST_F(AbilityPresentation, APhaseHoldsAParticleEffectOnItsActorForAsLongAsItLasts)
{
    DataAssetCache effects;
    (void)effects.Register("asset://fx/aura.sdata", std::string(kParticleEffectType),
                           ParticleTestContent::Compile(R"({ "emitters": [ { "rate": 20, "lifetime": [1, 1] } ] })"));
    Verbs->SetDataAssets(&effects);
    ParticleRuntime& particles = Entities.AddResource<ParticleRuntime>(ParticleLimits{ .Particles = 256 });
    const std::vector<std::string> errors = Present(R"({ "cues": [ { "key": "k_aura", "cue": "cue.glow",
        "sustain": [ { "lease": "vfx.attach", "arguments": { "effect": { "data": "asset://fx/aura.sdata" },
            "target": { "port": "actor" } } } ] } ] })",
                                                  "asset://cues/aura.sdata");
    ASSERT_TRUE(errors.empty()) << errors.front();
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    particles.Update(effects, 0.0);
    ASSERT_EQ(particles.Started().size(), 1u);
    const ParticleEffectHandle aura = particles.Started()[0];
    EXPECT_EQ(particles.Find(aura)->Kind, ParticleInstanceKind::Held);
    EXPECT_EQ(particles.Find(aura)->Anchor.Entity, Actor);
    Steps(5);
    particles.Update(effects, 0.0);
    EXPECT_TRUE(particles.Started().empty()) << "held, not taken again every tick";
    EXPECT_TRUE(particles.Contains(aura));
    Step({ { kFire, InputEdgeKind::Release } });
    ASSERT_TRUE(particles.Contains(aura));
    EXPECT_EQ(particles.Find(aura)->Kind, ParticleInstanceKind::Transient)
        << "let go when the phase ended, its particles left to fade";
    EXPECT_EQ(particles.Find(aura)->Emission, ParticleEmission::Stopped);
    particles.Clear();
    Verbs->SetDataAssets(nullptr);
}

TEST_F(AbilityPresentation, ACueSustainsAsManyAsItsContentNames)
{
    constexpr int kMany = 300;
    std::string bindings;
    for (int i = 0; i < kMany; ++i)
        bindings += std::string(i == 0 ? "" : ", ") + R"({ "lease": "test.glow" })";
    EXPECT_TRUE(Present(std::string(R"({ "cues": [ { "key": "k_many", "cue": "cue.glow", "sustain": [ )") + bindings
                            + " ] } ] }",
                        "asset://cues/many.sdata")
                    .empty());
    Grant(kGlowing);
    Step({ { kFire, InputEdgeKind::Press } });
    EXPECT_EQ(Glows.Held, kMany + 1);
    Step({ { kFire, InputEdgeKind::Release } });
    EXPECT_EQ(Glows.Held, 0);
}
