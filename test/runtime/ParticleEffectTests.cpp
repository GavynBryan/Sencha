// A particle effect as authored and as the runtime reads it: every value read
// and checked, curves baked into tables, and what cannot be played refused with
// the field that says why.

#include "ParticleTestContent.h"

#include <assets/data/DataAssetTypeRegistry.h>
#include <core/metadata/DataSchema.h>
#include <math/Angle.h>
#include <particles/ParticleEffect.h>

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

namespace
{
bool Compiles(std::string_view json, std::string& error, std::vector<AssetRef>* dependencies = nullptr)
{
    const std::optional<JsonValue> data = JsonParse(json);
    ParticleEffect effect;
    std::vector<AssetRef> listed;
    return data.has_value()
        && CompileParticleEffect(*data, effect, dependencies != nullptr ? *dependencies : listed, error);
}

JsonValue DefaultOf(const DataFieldSchema& field)
{
    return std::visit(
        [](const auto& value) -> JsonValue {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::monostate>)
                return JsonValue();
            else if constexpr (std::is_same_v<T, std::int64_t>)
                return JsonValue(static_cast<double>(value));
            else
                return JsonValue(value);
        },
        field.Default);
}
} // namespace

TEST(ParticleEffect, ReadsEveryFieldAndBakesItsCurves)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(R"({ "emitters": [ {
        "name": "sparks", "max_particles": 40, "rate": 20, "delay": 0.5, "duration": 2,
        "bursts": [ { "time": 0.3, "count": 4 }, { "time": 0, "count": 6 } ],
        "shape": "cone", "angle": 60,
        "lifetime": [0.5, 1.5], "speed": [2, 4], "size": [0.1, 0.3], "rotation": [0, 90], "spin": [-180, 180],
        "gravity": 1, "acceleration": [1, 0, 0], "drag": 2,
        "size_over_life": [ { "at": 0, "value": 2 }, { "at": 1, "value": 0 } ],
        "opacity_over_life": [ { "at": 0.5, "value": 1 }, { "at": 1, "value": 0 } ],
        "color_over_life": [ { "at": 0, "color": [1, 0, 0] } ],
        "texture": "asset://textures/dot.png", "flipbook": { "columns": 4, "rows": 2, "start_frame": [1, 6] },
        "additive": 0.25, "emissive": 3, "sort": true } ] })");
    ASSERT_EQ(effect->Emitters.size(), 1u);
    const ParticleEmitterDefinition& sparks = effect->Emitters[0];
    EXPECT_EQ(sparks.MaxParticles, 40u);
    ASSERT_EQ(sparks.Bursts.size(), 2u);
    EXPECT_FLOAT_EQ(sparks.Bursts[0].Time, 0.0f) << "bursts are kept in time order";
    EXPECT_EQ(sparks.Bursts[0].Count, 6u);
    EXPECT_FLOAT_EQ(sparks.EmissionEnd, 2.5f) << "the rate's end is later than the last burst";
    EXPECT_EQ(sparks.Shape, ParticleSpawnShape::Cone);
    EXPECT_NEAR(sparks.ConeCosine, 0.5f, 1e-6f);
    EXPECT_NEAR(sparks.Rotation.Max, std::numbers::pi_v<float> / 2.0f, 1e-6f) << "angles are radians at runtime";
    EXPECT_NEAR(sparks.Spin.Min, -std::numbers::pi_v<float>, 1e-6f);
    EXPECT_FLOAT_EQ(sparks.Acceleration.X, 1.0f);
    EXPECT_FLOAT_EQ(sparks.GravityScale, 1.0f);
    EXPECT_FLOAT_EQ(sparks.Acceleration.Y, 0.0f) << "gravity is the world's, not baked into the acceleration";
    EXPECT_FLOAT_EQ(sparks.SizeOverLife.Evaluate(0.0f), 2.0f);
    EXPECT_FLOAT_EQ(sparks.SizeOverLife.Evaluate(1.0f), 0.0f);
    EXPECT_FLOAT_EQ(sparks.OpacityOverLife.Evaluate(0.25f), 1.0f) << "flat before the first key";
    EXPECT_FLOAT_EQ(sparks.ColorOverLife.Evaluate(0.7f).X, 1.0f);
    EXPECT_FLOAT_EQ(sparks.ColorOverLife.Evaluate(0.7f).Y, 0.0f);
    EXPECT_EQ(sparks.FlipbookColumns, 4u);
    EXPECT_EQ(sparks.StartFrameMin, 1u);
    EXPECT_EQ(sparks.StartFrameMax, 6u);
    EXPECT_TRUE(sparks.SortParticles);
    EXPECT_NEAR(sparks.MaxReach, 0.3f * 2.0f * 0.5f * std::numbers::sqrt2_v<float>, 1e-6f)
        << "the largest size at the largest scale, turned to its corner";
    EXPECT_FALSE(sparks.Collision.Enabled) << "collision is off unless authored";
    EXPECT_FALSE(effect->Collides);
}

TEST(ParticleEffect, ReadsTheAirAndCollisionFields)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(R"({ "emitters": [ {
        "bursts": [ { "count": 4 } ], "lifetime": [1, 1], "drag": 1, "wind": 0.5, "turbulence": 0.2,
        "turbulence_frequency": 4, "collides": true, "on_contact": "bounce", "restitution": 0.3, "friction": 0.6,
        "bounces_per_step": 3, "hits_characters": true, "max_rays": 50, "out_of_rays": "destroy",
        "contact_effect": "asset://effects/splash.sdata", "contact_mark": "asset://marks/burn.sdata",
        "contact_chance": 0.25 },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "collides": true, "on_contact": "stop", "enabled": false } ] })");
    const ParticleEmitterDefinition& emitter = effect->Emitters[0];
    EXPECT_FLOAT_EQ(emitter.WindResponse, 0.5f);
    EXPECT_FLOAT_EQ(emitter.Turbulence, 0.2f);
    EXPECT_FLOAT_EQ(emitter.TurbulenceFrequency, 4.0f);
    const ParticleCollisionDefinition& collision = emitter.Collision;
    EXPECT_TRUE(collision.Enabled);
    EXPECT_EQ(collision.Response, ParticleContactResponse::Bounce);
    EXPECT_FLOAT_EQ(collision.Restitution, 0.3f);
    EXPECT_FLOAT_EQ(collision.Friction, 0.6f);
    EXPECT_EQ(collision.BouncesPerStep, 3u);
    EXPECT_TRUE(collision.HitsCharacters);
    EXPECT_EQ(collision.MaxRays, 50u);
    EXPECT_EQ(collision.OutOfRays, ParticleRayShortfall::Destroy);
    EXPECT_EQ(collision.ContactEffect, "asset://effects/splash.sdata");
    EXPECT_EQ(collision.ContactMark, "asset://marks/burn.sdata");
    EXPECT_FLOAT_EQ(collision.ContactChance, 0.25f);
    EXPECT_TRUE(effect->Collides);
    EXPECT_FALSE(effect->Emitters[1].Collision.Enabled) << "a disabled emitter spawns nothing to collide";
}

TEST(ParticleEffect, LeavesOutWhatWasNotAuthored)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(
        R"({ "emitters": [ { "bursts": [ { "count": 3 } ], "lifetime": [1, 1] } ] })");
    const ParticleEmitterDefinition& emitter = effect->Emitters[0];
    EXPECT_EQ(emitter.Shape, ParticleSpawnShape::Point);
    EXPECT_FLOAT_EQ(emitter.ConeCosine, -1.0f) << "a point spawns in every direction";
    EXPECT_FLOAT_EQ(emitter.SizeOverLife.Evaluate(0.4f), 1.0f);
    EXPECT_FLOAT_EQ(emitter.OpacityOverLife.Evaluate(0.4f), 1.0f);
    EXPECT_FLOAT_EQ(emitter.ColorOverLife.Evaluate(0.4f).Z, 1.0f);
    EXPECT_EQ(emitter.Acceleration, Vec3d::Zero());
    EXPECT_TRUE(emitter.Texture.empty());
    EXPECT_EQ(emitter.FlipbookColumns, 1u);
    EXPECT_FLOAT_EQ(emitter.EmissionEnd, 0.0f);
}

TEST(ParticleEffect, RefusesWhatCannotBePlayedNamingTheField)
{
    struct Case
    {
        const char* Json;
        const char* Field;
    };
    const Case cases[] = {
        { R"({ "emitters": [] })", "$.data.emitters" },
        { R"({ "emitters": [ { "lifetime": [1, 1] } ] })", "emitters[0].rate" },
        { R"({ "emitters": [ { "rate": 5, "loop": true, "lifetime": [1, 1] } ] })", "emitters[0].duration" },
        { R"({ "emitters": [ { "rate": 5, "loop": true, "duration": 0.01, "lifetime": [1, 1] } ] })", "emitters[0].duration" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1, "time": 1 } ], "loop": true, "duration": 1,
              "lifetime": [1, 1] } ] })", "emitters[0].bursts" },
        { R"({ "emitters": [ { "per_metre": -1, "lifetime": [1, 1] } ] })", "emitters[0].per_metre" },
        { R"({ "emitters": [ { "per_metre": 2, "inherit_velocity": 2, "lifetime": [1, 1] } ] })", "inherit_velocity" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [2, 1] } ] })", "emitters[0].lifetime" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [0, 1] } ] })", "emitters[0].lifetime" },
        { R"({ "emitters": [ { "bursts": [ { "count": 0 } ], "lifetime": [1, 1] } ] })", "bursts[0].count" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1, "time": -1 } ], "lifetime": [1, 1] } ] })", "bursts[0].time" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "shape": "torus" } ] })", "shape" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "radius": 2 } ] })", "radius" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "angle": 30 } ] })", "angle" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "shape": "cone", "angle": 200 } ] })", "angle" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "size": [0, 0] } ] })", "size" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "drag": -1 } ] })", "drag" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "max_particles": 0 } ] })", "max_particles" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "max_particles": 2.5 } ] })", "max_particles" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
              "size_over_life": [ { "at": 0.5, "value": 1 }, { "at": 0.5, "value": 2 } ] } ] })", "size_over_life[1].at" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
              "opacity_over_life": [ { "at": 0, "value": 2 } ] } ] })", "opacity_over_life[0].value" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
              "color_over_life": [ { "at": 0, "color": [2, 0, 0] } ] } ] })", "color_over_life[0].color" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
              "flipbook": { "columns": 2, "rows": 2, "start_frame": [0, 4] } } ] })", "flipbook.start_frame" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
              "flipbook": { "columns": 17 } } ] })", "flipbook.columns" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "additive": 1, "sort": true } ] })", "sort" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "additive": 1.5 } ] })", "additive" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "collides": true,
              "on_contact": "splash" } ] })", "on_contact" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "collides": true,
              "on_contact": "stop", "restitution": 0.9 } ] })", "restitution" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "collides": true,
              "on_contact": "destroy", "friction": 0.9 } ] })", "friction" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "collides": true,
              "bounces_per_step": 5 } ] })", "bounces_per_step" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "collides": true,
              "out_of_rays": "wait" } ] })", "out_of_rays" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "contact_chance": 2 } ] })",
          "contact_chance" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "turbulence": -1 } ] })", "turbulence" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "turbulence_frequency": 0 } ] })",
          "turbulence_frequency" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "facing": "sideways" } ] })", "facing" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "stretch": 0.2 } ] })", "stretch" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "facing": "flat",
              "max_stretch": 3 } ] })", "max_stretch" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "facing": "velocity",
              "max_stretch": 101 } ] })", "max_stretch" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "facing": "velocity",
              "rotation": [0, 90] } ] })", "rotation" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "facing": "upright",
              "spin": [-10, 10] } ] })", "spin" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "soft": 2.6 } ] })", "soft" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "render": "mesh",
              "mesh": "asset://meshes/dev/cube.smesh", "soft": 0.1 } ] })", "soft" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "render": "mesh",
              "mesh": "asset://meshes/dev/cube.smesh", "lit": true } ] })", "lit" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ], "when_unseen": "sleep" })",
          "$.data.when_unseen" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ], "far_rate": 0.5 })",
          "$.data.far_rate" },
        { R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ], "far_distance": -1 })",
          "$.data.far_distance" },
    };
    for (const Case& test : cases)
    {
        std::string error;
        EXPECT_FALSE(Compiles(test.Json, error)) << test.Json;
        EXPECT_NE(error.find(test.Field), std::string::npos) << "'" << error << "' names " << test.Field;
    }
    std::string error;
    std::string nine = R"({ "emitters": [)";
    for (int index = 0; index < 9; ++index)
        nine += std::string(index == 0 ? "" : ",") + R"({ "bursts": [ { "count": 1 } ], "lifetime": [1, 1] })";
    EXPECT_FALSE(Compiles(nine + "] }", error)) << "more emitters than an effect holds";
}

TEST(ParticleEffect, ReadsFacingAndTheLevelOfDetail)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(R"({ "emitters": [
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "size": [0.2, 0.4], "facing": "velocity",
          "stretch": 0.1, "max_stretch": 2 },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "size": [0.2, 0.4], "facing": "upright" },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "size": [0.2, 0.4], "facing": "flat", "spin": [10, 20] },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "size": [0.2, 0.4] } ],
        "when_unseen": "pause", "far_distance": 30, "far_rate": 0.5 })");
    const std::vector<ParticleEmitterDefinition>& emitters = effect->Emitters;
    EXPECT_EQ(emitters[0].Facing, ParticleFacing::Velocity);
    EXPECT_FLOAT_EQ(emitters[0].Stretch, 0.1f);
    EXPECT_FLOAT_EQ(emitters[0].MaxStretch, 2.0f);
    EXPECT_NEAR(emitters[0].MaxReach, std::sqrt(0.2f * 0.2f + 1.2f * 1.2f), 1e-5f)
        << "half its width across, half its width and half its longest stretch along";
    EXPECT_EQ(emitters[1].Facing, ParticleFacing::Upright);
    EXPECT_EQ(emitters[2].Facing, ParticleFacing::Flat);
    EXPECT_EQ(emitters[3].Facing, ParticleFacing::Camera) << "the default";
    for (std::size_t index = 1; index < 4; ++index)
        EXPECT_NEAR(emitters[index].MaxReach, 0.2f * std::numbers::sqrt2_v<float>, 1e-6f) << "a square's corner";
    EXPECT_EQ(effect->Detail.WhenUnseen, ParticleUnseenPolicy::Pause);
    EXPECT_FLOAT_EQ(effect->Detail.FarDistance, 30.0f);
    EXPECT_FLOAT_EQ(effect->Detail.FarRate, 0.5f);

    const std::shared_ptr<ParticleEffect> plain = ParticleTestContent::Compile(
        R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })");
    EXPECT_EQ(plain->Detail.WhenUnseen, ParticleUnseenPolicy::ByKind) << "left out, the instance's kind decides";
    EXPECT_FLOAT_EQ(plain->Detail.FarDistance, 0.0f);
}

TEST(ParticleEffect, AnEmitterThatNeverFinishesMakesItsEffectEndless)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(R"({ "emitters": [
        { "bursts": [ { "time": 0.5, "count": 2 } ], "delay": 1, "lifetime": [1, 1] },
        { "rate": 10, "lifetime": [1, 1] },
        { "per_metre": 4, "duration": 2, "inherit_velocity": 0.5, "lifetime": [1, 1] },
        { "bursts": [ { "count": 3 } ], "loop": true, "duration": 0.5, "lifetime": [1, 1] } ] })");
    const std::vector<ParticleEmitterDefinition>& emitters = effect->Emitters;
    EXPECT_FALSE(emitters[0].Endless);
    EXPECT_DOUBLE_EQ(emitters[0].EmissionEnd, 1.5) << "a burst counts from the end of the delay";
    EXPECT_TRUE(emitters[1].Endless) << "a rate with no duration lasts until stopped";
    EXPECT_TRUE(std::isinf(emitters[1].EmissionEnd));
    EXPECT_FALSE(emitters[2].Endless);
    EXPECT_FLOAT_EQ(emitters[2].PerMetre, 4.0f);
    EXPECT_FLOAT_EQ(emitters[2].InheritVelocity, 0.5f);
    EXPECT_DOUBLE_EQ(emitters[2].EmissionEnd, 2.0);
    EXPECT_TRUE(emitters[3].Endless && emitters[3].Loop);
    EXPECT_TRUE(effect->Endless);

    const std::shared_ptr<ParticleEffect> finite = ParticleTestContent::Compile(
        R"({ "emitters": [ { "rate": 5, "duration": 1, "lifetime": [1, 1] } ] })");
    EXPECT_FALSE(finite->Endless);
}

TEST(ParticleEffect, ListsEachTextureContactEffectAndContactMarkOnceAsADependency)
{
    std::string error;
    std::vector<AssetRef> dependencies;
    ASSERT_TRUE(Compiles(R"({ "emitters": [
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "texture": "asset://t/a.png",
          "collides": true, "contact_effect": "asset://e/splash.sdata", "contact_mark": "asset://m/burn.sdata" },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "texture": "asset://t/a.png",
          "collides": true, "contact_effect": "asset://e/splash.sdata", "contact_mark": "asset://m/burn.sdata" },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })",
                         error, &dependencies))
        << error;
    ASSERT_EQ(dependencies.size(), 3u);
    EXPECT_EQ(dependencies[0].Type, AssetType::Texture);
    EXPECT_EQ(dependencies[0].Path, "asset://t/a.png");
    EXPECT_EQ(dependencies[1].Type, AssetType::Data) << "a contact effect loads with the effect, as a texture does";
    EXPECT_EQ(dependencies[1].Path, "asset://e/splash.sdata");
    EXPECT_EQ(dependencies[2].Type, AssetType::Data);
    EXPECT_EQ(dependencies[2].Path, "asset://m/burn.sdata");

    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterParticleEffectData(types, schemas);
    const DataAssetTypeRegistration* registration = types.Find(kParticleEffectType);
    ASSERT_NE(registration, nullptr);
    ASSERT_NE(schemas.Find(kParticleEffectType), nullptr);
    const DataAssetCompileResult compiled = registration->Compile(*JsonParse(
        R"({ "emitters": [ { "bursts": [ { "count": 1 } ], "lifetime": [1, 1], "texture": "asset://t/a.png" } ] })"));
    ASSERT_TRUE(compiled.IsValid()) << compiled.Error;
    ASSERT_EQ(compiled.Dependencies.size(), 1u);
    EXPECT_EQ(compiled.Dependencies[0].Type, AssetType::Texture);
    EXPECT_EQ(compiled.Dependencies[0].Path, "asset://t/a.png");
}

TEST(ParticleLifetimeTable, IsExactAtItsEndsLinearBetweenAndClampedOutside)
{
    ParticleLifetimeTable<float> table;
    for (std::size_t sample = 0; sample < kParticleTableSamples; ++sample)
        table.Samples[sample] = static_cast<float>(sample);
    const float last = static_cast<float>(kParticleTableSamples - 1);
    struct Case
    {
        float Life;
        float Expected;
    };
    const Case cases[] = {
        { 0.0f, 0.0f },   { 1.0f, last }, { -3.0f, 0.0f }, { 7.0f, last },
        { 0.5f, last * 0.5f }, { 1.0f / last, 1.0f }, { 1.5f / last, 1.5f }, { (last - 0.25f) / last, last - 0.25f },
    };
    for (const Case& test : cases)
        EXPECT_NEAR(table.Evaluate(test.Life), test.Expected, 1e-4f) << "life " << test.Life;
}

TEST(ParticleEffect, BakesAKeyBetweenSamplesWithinOneSampleOfIt)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(R"({ "emitters": [ {
        "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
        "size_over_life": [ { "at": 0, "value": 0 }, { "at": 0.3, "value": 1 }, { "at": 1, "value": 1 } ] } ] })");
    const ParticleLifetimeTable<float>& size = effect->Emitters[0].SizeOverLife;
    for (float life = 0.0f; life <= 1.0f; life += 0.01f)
    {
        const float authored = life < 0.3f ? life / 0.3f : 1.0f;
        EXPECT_NEAR(size.Evaluate(life), authored, 1.0f / (0.3f * static_cast<float>(kParticleTableSamples - 1)))
            << "life " << life;
    }
}

TEST(ParticleEffect, TheFixtureEffectsPassTheirSchemaAndCompile)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterParticleEffectData(types, schemas);
    for (const char* name : { "impact_burst", "vent", "trail", "golden_placed", "bouncing_sparks", "settling_debris",
                              "spray", "splash", "falling_leaves", "spark_shower", "splash_ring", "golden_facing",
                              "ribbon_trail", "golden_ribbon_mesh" })
    {
        const std::filesystem::path path =
            std::filesystem::path(SENCHA_REPO_ROOT) / "test/fixtures/content/assets/effects" / (std::string(name) + ".sdata");
        std::ifstream file(path);
        ASSERT_TRUE(file.is_open()) << path;
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const std::optional<JsonValue> document = JsonParse(text);
        ASSERT_TRUE(document.has_value()) << path;
        ASSERT_EQ(document->Find("type")->AsString(), kParticleEffectType);
        const JsonValue& data = *document->Find("data");
        std::vector<DataValidationError> errors;
        EXPECT_TRUE(ValidateDataAgainstSchema(data, *schemas.Find(kParticleEffectType), errors))
            << name << ": " << FormatDataValidationErrors(errors);
        const DataAssetCompileResult compiled = types.Find(kParticleEffectType)->Compile(data);
        ASSERT_TRUE(compiled.IsValid()) << name << ": " << compiled.Error;
        for (const ParticleEmitterDefinition& emitter : static_cast<const ParticleEffect*>(compiled.Value.get())->Emitters)
        {
            const bool listed = std::ranges::any_of(compiled.Dependencies, [&](const AssetRef& dependency) {
                return dependency.Path == emitter.Texture;
            });
            EXPECT_TRUE(emitter.Texture.empty() || listed) << name << " names its textures";
        }
    }
}

// The schema's defaults are what an editor hides a field at; the compiler must take
// each of them where the field does not apply, or a hidden field would be refused.
TEST(ParticleEffect, EveryFieldThatDoesNotApplyIsAcceptedAtItsSchemaDefault)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterParticleEffectData(types, schemas);
    const DataSchema& schema = *schemas.Find(kParticleEffectType);
    const DataFieldSchema& emitter = *DataFieldElement(*FindChild(schema.Root, "emitters"));
    std::size_t refused = 0;
    for (const char* context : { R"({ "render": "ribbon", "rate": 10, "lifetime": [1, 1] })",
                                 R"({ "render": "mesh", "mesh": "asset://meshes/chunk.smesh", "rate": 10,
                                      "lifetime": [1, 1], "on_contact": "stop" })" })
    {
        const JsonValue base = *JsonParse(context);
        for (const DataFieldSchema& field : emitter.Children)
        {
            if (std::holds_alternative<std::monostate>(field.Default)
                || ParticleEmitterFieldUse(base, field.Key) != ParticleFieldUse::Refused)
                continue;
            JsonValue record = base;
            record.AsObject().emplace_back(field.Key, DefaultOf(field));
            JsonValue data(JsonValue::Object{ { "emitters", JsonValue(JsonValue::Array{ record }) } });
            ParticleEffect effect;
            std::vector<AssetRef> dependencies;
            std::string error;
            EXPECT_TRUE(CompileParticleEffect(data, effect, dependencies, error)) << field.Key << ": " << error;
            ++refused;
        }
    }
    EXPECT_GE(refused, 8u) << "the contexts reach the fields the compiler refuses";

    const DataFieldSchema& farRate = *FindChild(schema.Root, "far_rate");
    std::string error;
    const std::optional<JsonValue> effect = JsonParse(R"({ "emitters": [ { "rate": 1, "lifetime": [1, 1] } ] })");
    ASSERT_EQ(ParticleEffectFieldUse(*effect, "far_rate"), ParticleFieldUse::Refused);
    JsonValue data = *effect;
    data.AsObject().emplace_back("far_rate", DefaultOf(farRate));
    ParticleEffect compiled;
    std::vector<AssetRef> dependencies;
    EXPECT_TRUE(CompileParticleEffect(data, compiled, dependencies, error)) << error;
}

// The editors' question and the compiler's refusal are one answer: a member that does
// not apply is refused exactly when it holds something other than an inert value.
TEST(ParticleEffect, ARefusedMemberIsAcceptedWhileWhatItHoldsChangesNothing)
{
    struct Case
    {
        const char* Emitter;
        const char* Member;
        bool Refused;
    };
    const Case cases[] = {
        { R"({ "render": "mesh", "mesh": "asset://meshes/chunk.smesh",
               "opacity_over_life": [ { "at": 0, "value": 1 }, { "at": 1, "value": 1 } ] })",
          "opacity_over_life", false },
        { R"({ "render": "mesh", "mesh": "asset://meshes/chunk.smesh",
               "opacity_over_life": [ { "at": 0, "value": 1 }, { "at": 1, "value": 0 } ] })",
          "opacity_over_life", true },
        { R"({ "render": "ribbon", "rotation": [0, 0] })", "rotation", false },
        { R"({ "render": "ribbon", "rotation": [0, 90] })", "rotation", true },
        { R"({ "flipbook": { "columns": 1, "rows": 1 }, "render": "ribbon" })", "flipbook", false },
        { R"({ "flipbook": { "columns": 2, "rows": 1 }, "render": "ribbon" })", "flipbook", true },
        { R"({ "angle": 180 })", "angle", false },
        { R"({ "angle": 40 })", "angle", true },
        { R"({ "on_contact": "stop", "friction": 0.2 })", "friction", false },
        { R"({ "on_contact": "stop", "friction": 0.5 })", "friction", true },
        { R"({ "render": "ribbon", "bursts": [] })", "bursts", false },
        { R"({ "facing": "upright", "spin": [0, 0] })", "spin", false },
        { R"({ "turbulence_frequency": 3 })", "turbulence_frequency", false },
    };
    for (const Case& test : cases)
    {
        JsonValue emitter = *JsonParse(test.Emitter);
        EXPECT_EQ(IsParticleEmitterValueRefused(emitter, test.Member), test.Refused) << test.Emitter;
        emitter.AsObject().emplace_back("rate", JsonValue(10.0));
        emitter.AsObject().emplace_back("lifetime", *JsonParse("[1, 1]"));
        const JsonValue data(JsonValue::Object{ { "emitters", JsonValue(JsonValue::Array{ emitter }) } });
        ParticleEffect effect;
        std::vector<AssetRef> dependencies;
        std::string error;
        const bool compiled = CompileParticleEffect(data, effect, dependencies, error);
        EXPECT_EQ(compiled, !test.Refused) << test.Emitter << ": " << error;
        EXPECT_EQ(error.find(test.Member) != std::string::npos, test.Refused) << error;
    }
    EXPECT_FALSE(IsParticleEffectValueRefused(*JsonParse(R"({ "far_rate": 0 })"), "far_rate"));
    EXPECT_TRUE(IsParticleEffectValueRefused(*JsonParse(R"({ "far_rate": 0.5 })"), "far_rate"));
    EXPECT_FALSE(IsParticleEffectValueRefused(*JsonParse(R"({ "far_distance": 20, "far_rate": 0.5 })"), "far_rate"));
}

// Each member the table can refuse pairs its use with a real inert test and a reason:
// off its inert value it is refused, by name, saying why.
TEST(ParticleEffect, EveryRefusableMemberIsRefusedOffItsInertValueWithAReason)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterParticleEffectData(types, schemas);
    const DataFieldSchema& emitter = *DataFieldElement(*FindChild(schemas.Find(kParticleEffectType)->Root, "emitters"));
    const std::map<std::string, std::string> written = {
        { "rotation", "[0, 90]" },
        { "spin", "[0, 90]" },
        { "flipbook", R"({ "columns": 2, "rows": 1 })" },
        { "opacity_over_life", R"([{ "at": 0, "value": 1 }, { "at": 1, "value": 0 }])" },
        { "bursts", R"([{ "count": 2 }])" },
        { "mesh", R"("asset://meshes/chunk.smesh")" },
    };
    const auto offInert = [&](const DataFieldSchema& field) -> JsonValue {
        if (const auto found = written.find(field.Key); found != written.end())
            return *JsonParse(found->second);
        const JsonValue fallback = DefaultOf(field);
        if (fallback.IsBool())
            return JsonValue(!fallback.AsBool());
        if (fallback.IsNumber())
            return JsonValue(fallback.AsNumber() == field.Numeric.Maximum ? *field.Numeric.Minimum
                                                                         : *field.Numeric.Maximum);
        for (const DataEnumChoice& choice : field.EnumChoices)
            if (choice.Value != fallback.AsString())
                return JsonValue(choice.Value);
        ADD_FAILURE() << field.Key << " has no value off its inert one; name one above";
        return JsonValue();
    };
    std::set<std::string> refused;
    for (const char* context :
         { R"({ "render": "ribbon" })", R"({ "render": "mesh", "mesh": "asset://meshes/chunk.smesh", "on_contact": "stop" })",
           R"({ "facing": "upright" })", R"({ "facing": "velocity" })", R"({ "additive": 1 })", R"({})" })
    {
        for (const DataFieldSchema& field : emitter.Children)
        {
            JsonValue record = *JsonParse(context);
            if (ParticleEmitterFieldUse(record, field.Key) != ParticleFieldUse::Refused)
                continue;
            std::erase_if(record.AsObject(), [&](const auto& member) { return member.first == field.Key; });
            record.AsObject().emplace_back(field.Key, offInert(field));
            EXPECT_TRUE(IsParticleEmitterValueRefused(record, field.Key)) << field.Key << " in " << context;
            record.AsObject().emplace_back("rate", JsonValue(10.0));
            record.AsObject().emplace_back("lifetime", *JsonParse("[1, 1]"));
            const JsonValue data(JsonValue::Object{ { "emitters", JsonValue(JsonValue::Array{ record }) } });
            ParticleEffect effect;
            std::vector<AssetRef> dependencies;
            std::string error;
            EXPECT_FALSE(CompileParticleEffect(data, effect, dependencies, error)) << field.Key << " in " << context;
            const std::string named = "." + field.Key + ": ";
            const std::size_t at = error.find(named);
            EXPECT_TRUE(at != std::string::npos && error.size() > at + named.size())
                << field.Key << " is refused by name, saying why: " << error;
            refused.insert(field.Key);
        }
    }
    EXPECT_EQ(refused.size(), 20u) << "a member the table refuses needs a context reaching it";
}

TEST(ParticleEffect, WhatAFieldIsUsedForFollowsTheRecordsOtherSettings)
{
    struct Case
    {
        const char* Record;
        const char* Member;
        ParticleFieldUse Use;
    };
    const Case cases[] = {
        { R"({})", "angle", ParticleFieldUse::Refused },
        { R"({ "shape": "cone" })", "angle", ParticleFieldUse::Read },
        { R"({ "render": "ribbon" })", "rotation", ParticleFieldUse::Refused },
        { R"({ "render": "mesh" })", "rotation", ParticleFieldUse::Read },
        { R"({ "facing": "upright" })", "spin", ParticleFieldUse::Refused },
        { R"({ "facing": "upright" })", "facing_axis", ParticleFieldUse::Read },
        { R"({ "facing": "velocity" })", "facing_axis", ParticleFieldUse::Refused },
        { R"({ "additive": 1 })", "sort", ParticleFieldUse::Refused },
        { R"({})", "restitution", ParticleFieldUse::Idle },
        { R"({ "collides": true })", "restitution", ParticleFieldUse::Read },
        { R"({ "on_contact": "stop" })", "restitution", ParticleFieldUse::Refused },
        { R"({ "collides": true })", "contact_chance", ParticleFieldUse::Idle },
        { R"({ "collides": true, "contact_effect": "asset://effects/splash.sdata" })", "contact_chance",
          ParticleFieldUse::Read },
        { R"({ "collides": true, "contact_mark": "asset://marks/burn.sdata" })", "contact_chance",
          ParticleFieldUse::Read },
        { R"({})", "contact_mark", ParticleFieldUse::Idle },
        { R"({})", "turbulence_frequency", ParticleFieldUse::Idle },
        { R"({ "facing": "velocity" })", "stretch", ParticleFieldUse::Read },
        { R"({ "render": "sideways" })", "facing", ParticleFieldUse::Read },
        { R"({})", "lifetime", ParticleFieldUse::Read },
        { R"({})", "bursts", ParticleFieldUse::Read },
        { R"({ "render": "ribbon" })", "bursts", ParticleFieldUse::Refused },
    };
    for (const Case& test : cases)
        EXPECT_EQ(ParticleEmitterFieldUse(*JsonParse(test.Record), test.Member), test.Use)
            << test.Member << " in " << test.Record;
    EXPECT_EQ(ParticleEffectFieldUse(*JsonParse(R"({ "far_distance": 20 })"), "far_rate"), ParticleFieldUse::Read);
}

TEST(ParticleEffect, ADisabledEmitterKeepsItsPlaceAndSpawnsNothing)
{
    ParticleTestContent content;
    const char* both = R"({ "emitters": [
        { "bursts": [ { "count": 3 } ], "rate": 10, "lifetime": [1, 1] },
        { "bursts": [ { "count": 5 } ], "lifetime": [1, 1] } ] })";
    const char* firstOff = R"({ "emitters": [
        { "enabled": false, "bursts": [ { "count": 3 } ], "rate": 10, "lifetime": [1, 1] },
        { "bursts": [ { "count": 5 } ], "lifetime": [1, 1] } ] })";
    const std::shared_ptr<ParticleEffect> off = ParticleTestContent::Compile(firstOff);
    ASSERT_EQ(off->Emitters.size(), 2u) << "a disabled emitter is still there, so the next keeps its index";
    EXPECT_FALSE(off->Endless) << "its endless rate is gone with it";
    EXPECT_TRUE(off->Emitters[0].Bursts.empty());

    const DataAssetHandle whole = content.Add("both", both);
    const DataAssetHandle partial = content.Add("first_off", firstOff);
    (void)content.Emit(whole, Vec3d::Zero(), 7);
    const ParticleEffectHandle second = content.Emit(partial, Vec3d::Zero(), 7);
    const ParticleEffectInstance* instance = content.Runtime.Find(second);
    ASSERT_NE(instance, nullptr);
    EXPECT_EQ(instance->Emitters[0].Count, 0u);
    EXPECT_EQ(instance->Emitters[1].Count, 5u);

    std::string error;
    EXPECT_FALSE(Compiles(R"({ "emitters": [ { "enabled": 1, "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })",
                          error));
    EXPECT_NE(error.find("emitters[0].enabled"), std::string::npos) << error;
    EXPECT_FALSE(Compiles(R"({ "emitters": [ 3 ] })", error));
    EXPECT_EQ(error, "$.data.emitters[0]: an object") << "a refusal of the element itself names no member";
}

TEST(ParticleEffect, AKeyedEmitterPassesItsSchemaAndAKeyMayBeLeftOut)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterParticleEffectData(types, schemas);
    const std::optional<JsonValue> data = JsonParse(R"({ "emitters": [
        { "key": "a1b2c3d4e5f60718", "enabled": true, "bursts": [ { "count": 1 } ], "lifetime": [1, 1] },
        { "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })");
    ASSERT_TRUE(data.has_value());
    std::vector<DataValidationError> errors;
    EXPECT_TRUE(ValidateDataAgainstSchema(*data, *schemas.Find(kParticleEffectType), errors))
        << FormatDataValidationErrors(errors);
    EXPECT_TRUE(types.Find(kParticleEffectType)->Compile(*data).IsValid());

    const std::optional<JsonValue> repeated = JsonParse(R"({ "emitters": [
        { "key": "same", "bursts": [ { "count": 1 } ], "lifetime": [1, 1] },
        { "key": "same", "bursts": [ { "count": 1 } ], "lifetime": [1, 1] } ] })");
    errors.clear();
    EXPECT_FALSE(ValidateDataAgainstSchema(*repeated, *schemas.Find(kParticleEffectType), errors))
        << "two emitters never share a key";
}

TEST(ParticleLifetimeTable, BakingIsTheOneEvaluationOfAuthoredKeys)
{
    const std::shared_ptr<ParticleEffect> effect = ParticleTestContent::Compile(R"({ "emitters": [ {
        "bursts": [ { "count": 1 } ], "lifetime": [1, 1],
        "size_over_life": [ { "at": 0.1, "value": 0.5 }, { "at": 0.45, "value": 3 }, { "at": 0.8, "value": 1 } ] } ] })");
    const ParticleCurveKey<float> keys[] = { { 0.1f, 0.5f }, { 0.45f, 3.0f }, { 0.8f, 1.0f } };
    const ParticleLifetimeTable<float> baked = BakeParticleLifetimeTable<float>(keys);
    EXPECT_EQ(baked.Samples, effect->Emitters[0].SizeOverLife.Samples);
    EXPECT_FLOAT_EQ(baked.Evaluate(0.0f), 0.5f) << "flat before the first key";
    EXPECT_FLOAT_EQ(baked.Evaluate(1.0f), 1.0f) << "flat after the last";
    EXPECT_EQ(BakeParticleLifetimeTable<float>({}).Samples, ParticleLifetimeTable<float>{}.Samples);
}
