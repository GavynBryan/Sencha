#pragma once

#include "CapturedLog.h"

#include "GeneratedVerbCall.h"
#include <gtest/gtest.h>

#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityRegistry.h>
#include <app/EngineSchedule.h>
#include <app/EngineVocabulary.h>
#include <app/EngineVocabularyBindings.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredValueTraits.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <carry/BodyCarrySystem.h>
#include <carry/CarryEndedEvent.h>
#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleService.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <input/InputActionVocabulary.h>
#include <logic/InteractUse.h>
#include <logic/ResponseSet.h>
#include <logic/Responses.h>
#include <logic/ResponsesSystem.h>
#include <logic/graph/LogicGraph.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/graph/LogicGraphSystem.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/Collider.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformPropagation.h>

#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

// A pawn with one ability on a key, in a world whose things answer interact.use from authored data.
inline constexpr float kEyeHeight = 1.6f;

struct Mark
{
    double Value = 0.0;
    EntityId Instigator;
    EntityId Who;
    std::string Why;
};

struct MarkingVerb
{
    std::vector<Mark>* Marks = nullptr;
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        Mark mark;
        mark.Instigator = invocation.Instigator;
        if (invocation.Arguments != nullptr)
        {
            (void)invocation.Arguments->TryGetFloat(0, mark.Value);
            (void)invocation.Arguments->TryGetEntity(1, mark.Who);
            if (std::string_view why; invocation.Arguments->TryGetEnum(2, why))
                mark.Why = why;
        }
        Marks->push_back(mark);
        return VerbAdmission::Accepted;
    }
};

struct ReadyQuery
{
    std::unordered_set<EntityId, EntityIdHash> Unready;
    static AuthoredQueryStatus Evaluate(const ReadyQuery& self, std::span<const AuthoredValue> arguments,
                                        AuthoredValue& result)
    {
        EntityId target;
        if (arguments.empty() || !arguments[0].TryGetEntity(target))
            return AuthoredQueryStatus::InvalidArguments;
        result = AuthoredValue::Bool(!self.Unready.contains(target));
        return AuthoredQueryStatus::Value;
    }
};

inline InputActionEdge Press() { return { 0, InputEdgeKind::Press }; }
inline InputActionEdge Release() { return { 0, InputEdgeKind::Release }; }

struct UseSetup
{
    std::string Action = "use";
    double Range = 2.5;
    std::string Direction{}; // a JSON vector, or empty for the aim
    std::string Ability{}; // a whole ability, in place of one that only uses
};

inline std::string UseAbility(const UseSetup& setup)
{
    if (!setup.Ability.empty())
        return setup.Ability;
    std::string arguments = std::format(R"("activator": {{"port": "actor"}}, "range": {{"const": {}}})", setup.Range);
    if (!setup.Direction.empty())
        arguments += std::format(R"(, "direction": {{"const": {}}})", setup.Direction);
    return std::format(R"({{
        "input_default": {{"action": "{}"}},
        "prediction": "none",
        "phases": [{{
            "key": "use", "name": "Use",
            "enter": [{{"key": "use", "op": "invoke", "verb": "interact.use", "arguments": {{{}}}}}],
            "then": [{{"key": "done", "to": "end"}}]
        }}]
    }})",
                       setup.Action, arguments);
}

inline std::string UseBinding(double value, std::string_view policy = {}, std::string_view conditions = "[]")
{
    return std::format(R"({{"use": {{"on": "interact.use"{}{}, "sequence": {{"conditions": {},
        "commands": [{{"verb": "test.mark", "arguments": {{"value": {{"const": {}}}}}}}]}}}}}})",
                       policy.empty() ? "" : ", ", policy, conditions, value);
}

struct UseHarness
{
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    DataAssetTypeRegistry DataTypes;
    DataSchemaRegistry DataSchemas;
    DataAssetCache DataAssets;
    ConsoleService Console;
    LoggingProvider Logging;
    WorldComponentSchema Schema = MakeSchema();
    RuntimeWorld Runtime{ Schema };
    InputActionRegistry Actions;
    std::unique_ptr<VerbDispatcher> Verbs;
    std::unique_ptr<AuthoredEventDispatcher> Events;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    std::unique_ptr<EngineVocabularyBindings> Bindings;
    EngineSchedule Schedule;
    ResponsesSystem* Pass = nullptr;
    BodyCarrySystem* Carry = nullptr;
    std::vector<Mark> Marks;
    MarkingVerb Marking{ &Marks };
    ReadyQuery Ready;
    std::vector<VerbBindingToken> Tokens;
    AuthoredQueryBindingToken ReadyToken;
    EntityId Pawn;
    bool Held = false;
    const CapturedLog& Logged = Logging.AddSink<CapturedLog>();

    explicit UseHarness(const UseSetup& setup = {})
    {
        World& world = Runtime.Entities();
        RegisterAbilityKit(world);
        InstallAuthoredVocabulary(world);
        {
            VerbRegistrationScope verbs(*FindVerbRegistry(world), "test");
            VerbDefinition mark;
            mark.Name = "test.mark";
            mark.Arguments.Children.push_back(MakeDataField(DataFieldKind::Float, "value", "Value"));
            DataFieldSchema who = MakeDataField(DataFieldKind::Entity, "who", "Who");
            who.Required = false;
            mark.Arguments.Children.push_back(std::move(who));
            DataFieldSchema why = MakeDataField(DataFieldKind::Enum, "why", "Why");
            AuthoredValueTraits<CarryEnd>::Describe(why);
            why.Required = false;
            mark.Arguments.Children.push_back(std::move(why));
            (void)verbs.Declare(std::move(mark));
            AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(world), "test");
            AuthoredQueryDefinition ready;
            ready.Name = "test.ready";
            ready.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
            ready.Result = MakeDataField(DataFieldKind::Bool, "result", "Ready");
            (void)queries.Declare(std::move(ready));
            EXPECT_TRUE(CommitTogether(verbs, queries));
        }
        EXPECT_TRUE(InstallEngineVocabulary(world));

        Actions.Rebuild(std::vector<InputActionDefinition>{ { .Name = setup.Action } });
        world.SetResource(InputActionVocabulary{ &Actions, 1 });
        world.AddResource<InputActionState>().Configure(1);

        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(world));
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(world));
        Bindings = std::make_unique<EngineVocabularyBindings>(world, Loop.GetSimulationClock(), *Verbs);
        Tokens.push_back(Verbs->Bind(Verbs->Registry().Find("test.mark"), Marking));
        ReadyToken = Queries->Bind<&ReadyQuery::Evaluate>(Queries->Registry().Find("test.ready"), std::as_const(Ready));

        RegisterPhysics(Schedule);
        RegisterAbilityKitSystems(Schedule, AbilityHost{ .Verbs = Verbs.get(), .Queries = Queries.get() });
        Events = std::make_unique<AuthoredEventDispatcher>(*FindAuthoredEventRegistry(world),
                                                           Logging.GetLogger<AuthoredEventDispatcher>());
        Pass = &RegisterResponsesSystem(Schedule, world,
                                        { .Clock = Loop.GetSimulationClock(),
                                          .Verbs = *Verbs,
                                          .Events = *Events,
                                          .Queries = Queries.get(),
                                          .DataAssets = &DataAssets },
                                        Console.Registry(), Logging);
        RegisterLogicGraphData(DataTypes, DataSchemas);
        (void)RegisterLogicGraphSystem(Schedule, world,
                                       { .Clock = Loop.GetSimulationClock(),
                                         .Verbs = *Verbs,
                                         .Events = *Events,
                                         .Queries = Queries.get(),
                                         .DataAssets = &DataAssets },
                                       Console.Registry(), Logging);
        Carry = &Schedule.Register<BodyCarrySystem>(
            BodyCarrySystem::Services{ .Physics = &Physics(), .Events = Events.get() });
        Schedule.After<PhysicsStepSystem, BodyCarrySystem>();
        Schedule.Init();
        Bindings->BindCarrying(Physics(), *Carry, *Verbs, *Queries);
        Bindings->BindPhysics(Physics(), *Queries);
        Bindings->BindInteraction(Physics(), *Events, *Verbs);

        Pawn = MakePawn(setup);
    }

    ~UseHarness()
    {
        Schedule.Shutdown();
        Tokens.clear();
        Bindings.reset();
    }

    static WorldComponentSchema MakeSchema()
    {
        WorldComponentSchema schema;
        RegisterEngineRuntimeComponents(schema);
        schema.Seal();
        return schema;
    }

    World& Entities() { return Runtime.Entities(); }
    PhysicsWorld& Physics() { return Schedule.Get<PhysicsStepSystem>()->GetSimulation(); }

    static void Place(World& world, EntityId entity, Vec3d position)
    {
        Transform3f pose = Transform3f::Identity();
        pose.Position = position;
        world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
    }

    EntityId MakePawn(const UseSetup& setup)
    {
        World& world = Entities();
        const EntityId pawn = world.CreateEntity();
        Place(world, pawn, Vec3d(0.0f, kEyeHeight, 0.0f));
        world.AddComponent<LookOrientation>(pawn, LookOrientation{});
        world.AddComponent<InputActionSourceRef>(pawn, InputActionSourceRef{});
        world.AddComponent<AbilityGrants>(pawn, AbilityGrants{});

        AbilityDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<AbilityDiagnostic> diagnostics;
        const std::optional<JsonValue> json = JsonParse(UseAbility(setup));
        EXPECT_TRUE(json.has_value());
        EXPECT_TRUE(CompileAbilityDeclaration(*json, declaration, dependencies, diagnostics))
            << (diagnostics.empty() ? "" : diagnostics.front().Message);
        AbilityDefinition definition;
        EXPECT_TRUE(ResolveAbilityDeclaration(declaration, "asset://abilities/use.sdata",
                                              MakeAbilityResolveEnvironment(world), definition, diagnostics))
            << (diagnostics.empty() ? "" : diagnostics.front().Path + " " + diagnostics.front().Message);
        const AbilityId ability =
            world.GetResource<AbilityRegistry>().Define("asset://abilities/use.sdata", std::move(definition));
        const std::uint16_t entry = world.GetResource<AbilityGrantEntries>().Intern({ "use", ability, {} });
        (void)GrantAbility(world, pawn, ability, AbilityGrantKind::Authored, entry);
        return pawn;
    }

    void Look(float yaw, float pitch = 0.0f)
    {
        LookOrientation* look = Entities().TryGet<LookOrientation>(Pawn);
        look->Yaw = yaw;
        look->Pitch = pitch;
    }

    Vec3d Ahead(float yaw, float distance)
    {
        const float yawBefore = std::as_const(Entities()).TryGet<LookOrientation>(Pawn)->Yaw;
        Look(yaw);
        const Aim aim = AimOf(Entities(), Pawn);
        Look(yawBefore);
        return aim.Origin + aim.Direction * distance;
    }

    EntityId Usable(Vec3d at, std::string_view bindings, bool trigger = false)
    {
        World& world = Entities();
        const EntityId usable = world.CreateEntity();
        Place(world, usable, at);
        Collider collider;
        collider.Shape = CollisionShape::MakeBox(Vec3d(0.2f, 0.2f, 0.2f));
        collider.IsTrigger = trigger;
        world.AddComponent<Collider>(usable, collider);
        world.AddComponent<Responses>(usable, Responses{});
        const std::optional<JsonValue> parsed = JsonParse(bindings);
        EXPECT_TRUE(parsed && SetResponseBindings(world, usable, *parsed)) << bindings;
        return usable;
    }

    // A wall that runs `graph`.
    EntityId GraphOn(Vec3d at, std::string_view graph)
    {
        const EntityId entity = Wall(at, Vec3d(0.2f, 0.2f, 0.2f));
        const std::optional<JsonValue> data = JsonParse(graph);
        EXPECT_TRUE(data.has_value()) << graph;
        DataAssetCompileResult read = DataTypes.Find(kLogicGraphType)->Compile(*data);
        EXPECT_NE(read.Value, nullptr) << read.Error;
        const DataAssetHandle asset =
            DataAssets.Register("asset://graphs/used.sdata", std::string(kLogicGraphType), read.Value);
        Entities().AddComponent<LogicGraph>(entity, LogicGraph{ .Graph = asset });
        return entity;
    }

    EntityId Wall(Vec3d at, Vec3d halfExtents)
    {
        World& world = Entities();
        const EntityId wall = world.CreateEntity();
        Place(world, wall, at);
        Collider collider;
        collider.Shape = CollisionShape::MakeBox(halfExtents);
        world.AddComponent<Collider>(wall, collider);
        return wall;
    }

    void Step(std::vector<InputActionEdge> edges = {})
    {
        World& world = Entities();
        const FrameZoneView& zones = Runtime.BuildFrameView();
        const FixedSimTime time = Loop.GetSimulationClock().BeginFixedTick();
        InputActionState& state = world.GetResource<InputActionState>();
        std::span<InputActionValue> values = state.BeginTick(time.TickIndex);
        for (const InputActionEdge& edge : edges)
        {
            Held = edge.Kind == InputEdgeKind::Press;
            (void)state.TickEdgeStorage().Append(edge);
        }
        values[0].Flags = Held ? InputActionFlags::Held : InputActionFlags::None;
        FixedLogicContext logic{ .Config = Config, .Runtime = Loop, .Time = time, .Entities = world,
                                 .Partitions = zones.Logic };
        Schedule.RunFixedLogic(logic);
        PhysicsContext physics{ Config, Loop, time, world, zones.Physics, &zones.Logic };
        Schedule.RunPhysics(physics);
        PropagateTransforms(world, zones.Logic, TransformPropagationDomain::Simulation);
        Runtime.EndFrameView();
        Loop.GetSimulationClock().EndFixedTick();
    }

    void Steps(int count)
    {
        for (int i = 0; i < count; ++i)
            Step();
    }

    void Use()
    {
        Step({ Press() });
        Step({ Release() });
        Steps(2);
    }

    [[nodiscard]] UseCandidate Candidate(float range = 2.5f)
    {
        const PhysicsQueries queries(Physics());
        return FindUseCandidate(*Events, Entities(), queries, nullptr, Pawn, AimOf(Entities(), Pawn), range);
    }

    [[nodiscard]] std::vector<double> Values() const
    {
        std::vector<double> values;
        for (const Mark& mark : Marks)
            values.push_back(mark.Value);
        return values;
    }

    void BecomeClient() { Entities().SetResource(SimulationAuthority{ .Authoritative = false }); }
};
