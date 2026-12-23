#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/MovementProfileData.h>
#include <movement/MovementProfileRuntime.h>

#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <optional>
#include <span>
#include <string>
#include <variant>

namespace
{
    std::shared_ptr<const CompiledMovementProfile> CompileProfile(
        DataAssetTypeRegistry& types,
        DataSchemaRegistry& schemas,
        std::string_view json)
    {
        RegisterMovementProfileData(types, schemas);
        const auto parsed = JsonParse(json);
        if (!parsed || !parsed->IsObject())
            return {};

        const DataSchema* schema = schemas.Find("movement.profile");
        if (schema == nullptr)
            return {};
        std::vector<DataValidationError> errors;
        if (!ValidateDataAgainstSchema(*parsed, *schema, errors))
            return {};

        const DataAssetTypeRegistration* type = types.Find("movement.profile");
        if (type == nullptr)
            return {};
        DataAssetCompileResult result = type->Compile(*parsed);
        return std::static_pointer_cast<const CompiledMovementProfile>(result.Value);
    }
}

TEST(MovementProfileData, OrderedLayersResolveAndTrace)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "test",
        "layers": [
            { "set": { "acceleration": 20, "gravity_scale": 1, "jump_speed": 6 } },
            { "when": { "support": "none" },
              "set": { "acceleration": 8 },
              "scale": { "gravity_scale": 0.5 } },
            { "when": { "tags": { "all": ["movement.gliding"] } },
              "set": { "gravity_scale": 0.2 },
              "add": { "acceleration": 2 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);

    GameplayTagRegistry tags;
    const auto gliding = tags.RegisterTag("movement.gliding");
    ASSERT_TRUE(gliding.has_value());

    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags,
        [](std::string_view name)
        {
            return name == "movement.mode.free" ? LocomotionModeId{1} : LocomotionModeId{};
        });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    GameplayTagContainer activeTags;
    activeTags.Grant(*gliding);
    MovementResolveContext context;
    context.Support = SupportKind::None;
    context.Mode = LocomotionModeId{1};
    context.Tags = &activeTags;

    const MovementResolveResult resolved = ResolveMovementTuning(
        *bound.Profile, context, 7.0f, true);
    EXPECT_FLOAT_EQ(resolved.Tuning.MaxSpeed, 7.0f);
    EXPECT_FLOAT_EQ(resolved.Tuning.Acceleration, 10.0f);
    EXPECT_FLOAT_EQ(resolved.Tuning.GravityScale, 0.2f);
    EXPECT_FLOAT_EQ(resolved.Tuning.JumpSpeed, 6.0f);
    ASSERT_EQ(resolved.Trace.size(), 3u);
    EXPECT_TRUE(resolved.Trace[0].Matched);
    EXPECT_TRUE(resolved.Trace[1].Matched);
    EXPECT_TRUE(resolved.Trace[2].Matched);
}

TEST(MovementProfileData, TheSpeedLimitIsTheDefaultUntilALayerGivesOne)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "limited",
        "layers": [
            { "set": { "max_speed": 4 } },
            { "when": { "support": "none" }, "set": { "speed_limit": 30 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);
    GameplayTagRegistry registry;
    const MovementProfileBindResult bound =
        BindMovementProfile(*profile, registry, [](std::string_view) { return LocomotionModeId{}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    const GameplayTagContainer tags{};
    MovementResolveContext context;
    context.Tags = &tags;
    context.Support = SupportKind::Stable;
    EXPECT_FLOAT_EQ(ResolveMovementTuning(*bound.Profile, context, 7.0f, false).Tuning.SpeedLimit,
                    kDefaultCharacterSpeedLimit);
    context.Support = SupportKind::None;
    EXPECT_FLOAT_EQ(ResolveMovementTuning(*bound.Profile, context, 7.0f, false).Tuning.SpeedLimit, 30.0f);
}

TEST(MovementProfileData, AStrideLengthIsUnsetUntilALayerGivesOne)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "strides",
        "layers": [
            { "set": { "stride_length": 2.4 } },
            { "when": { "tags": { "all": ["movement.crouched"] } }, "scale": { "stride_length": 0.5 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);
    GameplayTagRegistry tags;
    const auto crouched = tags.RegisterTag("movement.crouched");
    ASSERT_TRUE(crouched.has_value());
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{ 1 }; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    GameplayTagContainer standing;
    MovementResolveContext context;
    context.Mode = LocomotionModeId{ 1 };
    context.Tags = &standing;
    EXPECT_FLOAT_EQ(ResolveMovementTuning(*bound.Profile, context, 7.0f, false).Tuning.StrideLength, 2.4f);

    GameplayTagContainer crouching;
    crouching.Grant(*crouched);
    context.Tags = &crouching;
    EXPECT_FLOAT_EQ(ResolveMovementTuning(*bound.Profile, context, 7.0f, false).Tuning.StrideLength, 1.2f);

    EXPECT_FLOAT_EQ(ResolvedMovementTuning{}.StrideLength, 0.0f);
}

TEST(MovementProfileData, LayerNamesSurviveCompileAndBind)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "named",
        "layers": [
            { "name": "Ground base", "set": { "friction": 4 } },
            { "when": { "support": "none" }, "set": { "friction": 0 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);
    ASSERT_EQ(profile->Layers.size(), 2u);
    EXPECT_EQ(profile->Layers[0].Name, "Ground base");
    EXPECT_TRUE(profile->Layers[1].Name.empty());

    GameplayTagRegistry tags;
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{1}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;
    EXPECT_EQ(bound.Profile->Layers[0].Name, "Ground base");
    EXPECT_TRUE(bound.Profile->Layers[1].Name.empty());

    MovementResolveContext context;
    context.Support = SupportKind::None;
    const MovementResolveResult resolved = ResolveMovementTuning(
        *bound.Profile, context, 7.0f, true);
    ASSERT_EQ(resolved.Trace.size(), 2u);
    EXPECT_EQ(resolved.Trace[0].Name, "Ground base");
    EXPECT_TRUE(resolved.Trace[1].Name.empty());
}

// Profiles authored before layer names existed must keep loading unchanged;
// the field is optional precisely so no migration is required.
TEST(MovementProfileData, NamelessLayersStillCompile)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "player_movement",
        "layers": [
            { "set": { "max_speed": 4.5, "friction": 4.0 } },
            { "when": { "support": "none" }, "set": { "friction": 0.0 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);
    ASSERT_EQ(profile->Layers.size(), 2u);
    EXPECT_TRUE(profile->Layers[0].Name.empty());
    EXPECT_FLOAT_EQ(*profile->Layers[0].Set.MaxSpeed, 4.5f);
}

// The per-layer snapshot is what authoring and in-game diagnostics read to show
// which layer last moved a coefficient, so it must match an incremental
// application of the same layers.
TEST(MovementProfileData, TraceSnapshotsRecordPerLayerEffectiveValues)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "snapshots",
        "layers": [
            { "set": { "friction": 4, "gravity_scale": 2 } },
            { "when": { "support": "stable" }, "set": { "friction": 9 } },
            { "when": { "support": "none" }, "scale": { "gravity_scale": 0.5 },
              "add": { "friction": 1 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);

    GameplayTagRegistry tags;
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{1}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    MovementResolveContext context;
    context.Support = SupportKind::None;
    const MovementResolveResult resolved = ResolveMovementTuning(
        *bound.Profile, context, 7.0f, true);

    ASSERT_EQ(resolved.Trace.size(), 3u);
    EXPECT_FLOAT_EQ(resolved.Trace[0].After.Friction, 4.0f);
    EXPECT_FLOAT_EQ(resolved.Trace[0].After.GravityScale, 2.0f);

    // The unmatched layer carries the running values forward untouched.
    EXPECT_FALSE(resolved.Trace[1].Matched);
    EXPECT_FLOAT_EQ(resolved.Trace[1].After.Friction, 4.0f);

    EXPECT_TRUE(resolved.Trace[2].Matched);
    EXPECT_FLOAT_EQ(resolved.Trace[2].After.Friction, 5.0f);
    EXPECT_FLOAT_EQ(resolved.Trace[2].After.GravityScale, 1.0f);
    EXPECT_FLOAT_EQ(resolved.Trace.back().After.Friction, resolved.Tuning.Friction);
    EXPECT_FLOAT_EQ(resolved.Trace.back().After.GravityScale, resolved.Tuning.GravityScale);
}

TEST(MovementProfileData, TuningFieldTableCoversEveryCoefficient)
{
    const std::span<const MovementTuningField> fields = MovementTuningFields();
    ASSERT_EQ(fields.size(), 10u);

    // Every row must address a distinct pair; a copy-paste slip in the table
    // would otherwise silently drop or double-apply a coefficient.
    MovementTuningPatch patch;
    ResolvedMovementTuning tuning;
    for (std::size_t index = 0; index < fields.size(); ++index)
    {
        patch.*fields[index].Patch = static_cast<float>(index + 1);
        tuning.*fields[index].Resolved = static_cast<float>(index + 1);
    }
    for (std::size_t index = 0; index < fields.size(); ++index)
    {
        ASSERT_TRUE((patch.*fields[index].Patch).has_value());
        EXPECT_FLOAT_EQ(*(patch.*fields[index].Patch), static_cast<float>(index + 1));
        EXPECT_FLOAT_EQ(tuning.*fields[index].Resolved, static_cast<float>(index + 1));
    }
}

// Presentation is authored in the schema rather than hardcoded in the editor,
// so a surface that renders a profile well does so from data any subtype can
// carry.
TEST(MovementProfileData, SchemaCarriesPresentationHints)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterMovementProfileData(types, schemas);
    const DataSchema* schema = schemas.Find("movement.profile");
    ASSERT_NE(schema, nullptr);

    const DataFieldSchema* layers = FindChild(schema->Root, "layers");
    ASSERT_NE(layers, nullptr);
    EXPECT_EQ(layers->Editor.Widget, "cards");
    EXPECT_EQ(layers->Editor.TitleKey, "name");
    ASSERT_FALSE(layers->Children.empty());
    ASSERT_NE(FindChild(layers->Children.front(), layers->Editor.TitleKey), nullptr)
        << "the title key must name a real member of the element";

    const DataFieldSchema* modes = FindChild(schema->Root, "modes");
    ASSERT_NE(modes, nullptr);
    EXPECT_EQ(modes->Editor.Widget, "cards");
    EXPECT_EQ(modes->Editor.TitleKey, "mode");
    ASSERT_FALSE(modes->Children.empty());
    EXPECT_NE(FindChild(modes->Children.front(), modes->Editor.TitleKey), nullptr);

    const DataFieldSchema* modeLayers = FindChild(modes->Children.front(), "layers");
    ASSERT_NE(modeLayers, nullptr);
    EXPECT_EQ(modeLayers->Editor.Widget, "cards");

    for (const char* op : { "set", "scale", "add" })
    {
        const DataFieldSchema* patch = FindChild(layers->Children.front(), op);
        ASSERT_NE(patch, nullptr) << op;
        EXPECT_EQ(patch->Editor.Widget, "compact") << op;
    }
}

// Adding a coefficient must not move the character on its own: multiplying
// starts at the identity, replacing and offsetting at zero.
TEST(MovementProfileData, AddedCoefficientsStartNeutral)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterMovementProfileData(types, schemas);
    const DataSchema* schema = schemas.Find("movement.profile");
    ASSERT_NE(schema, nullptr);
    const DataFieldSchema* layer = &FindChild(schema->Root, "layers")->Children.front();

    const auto neutralOf = [layer](const char* op)
    {
        const DataFieldSchema* patch = FindChild(*layer, op);
        EXPECT_NE(patch, nullptr) << op;
        return patch;
    };

    for (const MovementTuningField& field : MovementTuningFields())
    {
        const DataFieldSchema* scaled = FindChild(*neutralOf("scale"), field.Key);
        ASSERT_NE(scaled, nullptr) << field.Key;
        ASSERT_TRUE(std::holds_alternative<double>(scaled->Default)) << field.Key;
        EXPECT_DOUBLE_EQ(std::get<double>(scaled->Default), 1.0) << field.Key;

        for (const char* op : { "set", "add" })
        {
            const DataFieldSchema* other = FindChild(*neutralOf(op), field.Key);
            ASSERT_NE(other, nullptr) << field.Key;
            ASSERT_TRUE(std::holds_alternative<double>(other->Default)) << field.Key;
            EXPECT_DOUBLE_EQ(std::get<double>(other->Default), 0.0) << field.Key;
        }
    }
}

TEST(MovementProfileData, BindingRejectsUnknownNames)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "bad",
        "layers": [
            { "when": { "tags": { "all": ["missing.tag"] } },
              "set": { "friction": 0 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);

    GameplayTagRegistry tags;
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{1}; });
    EXPECT_FALSE(bound.IsValid());
    EXPECT_NE(bound.Error.find("missing.tag"), std::string::npos);
}

// The tick a jump launches on still reads as stable support, so support alone
// cannot express "different coefficients while taking off". The request is a
// fact about the tick, known before locomotion runs, which is what makes it
// expressible as a condition at all.
TEST(MovementProfileData, AJumpingTickCanCarryItsOwnCoefficients)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "launch",
        "layers": [
            { "set": { "friction": 4.0 } },
            { "when": { "jump": true }, "set": { "friction": 0.0 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);

    GameplayTagRegistry tags;
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{1}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    MovementResolveContext standing;
    standing.Support = SupportKind::Stable;
    EXPECT_FLOAT_EQ(
        ResolveMovementTuning(*bound.Profile, standing, 7.0f, false).Tuning.Friction,
        4.0f);

    MovementResolveContext launching = standing;
    launching.Jump = true;
    EXPECT_FLOAT_EQ(
        ResolveMovementTuning(*bound.Profile, launching, 7.0f, false).Tuning.Friction,
        0.0f);
}

// A layer asking for the absence of a jump is the same mechanism, and proves
// the condition is compared rather than merely tested for presence.
TEST(MovementProfileData, ALayerCanRequireThatNoJumpWasAskedFor)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "grounded_only",
        "layers": [
            { "when": { "jump": false }, "set": { "friction": 9.0 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);

    GameplayTagRegistry tags;
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{1}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    MovementResolveContext resting;
    EXPECT_FLOAT_EQ(
        ResolveMovementTuning(*bound.Profile, resting, 7.0f, false).Tuning.Friction,
        9.0f);

    MovementResolveContext launching;
    launching.Jump = true;
    EXPECT_FLOAT_EQ(
        ResolveMovementTuning(*bound.Profile, launching, 7.0f, false).Tuning.Friction,
        ResolvedMovementTuning{}.Friction);
    const MovementResolveResult traced = ResolveMovementTuning(*bound.Profile, launching, 7.0f, true);
    ASSERT_EQ(traced.Trace.size(), 1u);
    EXPECT_EQ(traced.Trace[0].Failure, "this tick asks for a jump");
}

TEST(MovementProfileData, ALayerCanAskForSlipperyGround)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "slips",
        "layers": [
            { "set": { "friction": 8.0 } },
            { "when": { "surface_friction_at_most": 0.03 }, "scale": { "friction": 0.5 } }
        ],
        "modes": []
    })");
    ASSERT_NE(profile, nullptr);
    GameplayTagRegistry tags;
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags, [](std::string_view) { return LocomotionModeId{1}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    struct Case
    {
        SupportKind Support;
        float SurfaceFriction;
        float Resolved;
    };
    for (const Case& at : { Case{ SupportKind::Stable, 0.02f, 4.0f }, Case{ SupportKind::Stable, 0.03f, 4.0f },
                            Case{ SupportKind::Steep, 0.02f, 4.0f }, Case{ SupportKind::Stable, 0.2f, 8.0f },
                            Case{ SupportKind::None, 0.02f, 8.0f } })
    {
        MovementResolveContext context;
        context.Support = at.Support;
        context.SurfaceFriction = at.SurfaceFriction;
        EXPECT_FLOAT_EQ(ResolveMovementTuning(*bound.Profile, context, 7.0f, false).Tuning.Friction, at.Resolved)
            << "support " << static_cast<int>(at.Support) << ", surface friction " << at.SurfaceFriction;
    }
}

TEST(MovementProfileData, ModeSustainUsesBoundTagIds)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto profile = CompileProfile(types, schemas, R"({
        "name": "flight",
        "layers": [],
        "modes": [
            { "mode": "movement.mode.flight",
              "sustain": { "all": ["volume.flight"] },
              "layers": [] }
        ]
    })");
    ASSERT_NE(profile, nullptr);

    GameplayTagRegistry tags;
    const auto volume = tags.RegisterTag("volume.flight");
    ASSERT_TRUE(volume.has_value());
    const MovementProfileBindResult bound = BindMovementProfile(
        *profile, tags,
        [](std::string_view name)
        {
            return name == "movement.mode.flight" ? LocomotionModeId{2} : LocomotionModeId{};
        });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;

    GameplayTagContainer active;
    EXPECT_FALSE(MovementModeSustainMatches(*bound.Profile, LocomotionModeId{2}, active));
    active.Grant(*volume);
    EXPECT_TRUE(MovementModeSustainMatches(*bound.Profile, LocomotionModeId{2}, active));
}

TEST(MovementProfileData, ASwimBlockIsReadAndWithoutOneThereIsNone)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    const auto swims = CompileProfile(types, schemas, R"({
        "name": "test", "layers": [], "swim": { "enter_immersion": 0.8, "climb_out_height": 0.5 }
    })");
    ASSERT_NE(swims, nullptr);
    ASSERT_TRUE(swims->Swim.has_value());
    EXPECT_FLOAT_EQ(swims->Swim->EnterImmersion, 0.8f);
    EXPECT_FLOAT_EQ(swims->Swim->LeaveImmersion, SwimTuning{}.LeaveImmersion);
    EXPECT_FLOAT_EQ(swims->Swim->ClimbOutHeight, 0.5f);

    GameplayTagRegistry tags;
    const MovementProfileBindResult bound =
        BindMovementProfile(*swims, tags, [](std::string_view) { return LocomotionModeId{}; });
    ASSERT_TRUE(bound.IsValid()) << bound.Error;
    EXPECT_TRUE(bound.Profile->Swim.has_value());

    const auto walks = CompileProfile(types, schemas, R"({ "name": "test", "layers": [] })");
    ASSERT_NE(walks, nullptr);
    EXPECT_FALSE(walks->Swim.has_value());
}

TEST(MovementProfileData, ASwimBlockThatCouldNotSettleIsRefused)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    for (const char* swim : { R"({ "leave_immersion": 0.8 })", R"({ "leave_immersion": 0 })",
                              R"({ "float_immersion": 0.5 })" })
    {
        const std::string json = std::string(R"({ "name": "test", "layers": [], "swim": )") + swim + "}";
        EXPECT_EQ(CompileProfile(types, schemas, json), nullptr) << swim;
    }
}
