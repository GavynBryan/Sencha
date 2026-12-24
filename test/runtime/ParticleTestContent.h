#pragma once

#include <assets/data/DataAssetCache.h>
#include <core/json/JsonParser.h>
#include <math/Mat.h>
#include <particles/ParticleEffect.h>
#include <particles/ParticleRuntime.h>
#include <render/CameraProjection.h>
#include <render/extract/Camera.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <cstring>
#include <iterator>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

// Every column of every living particle, emitter by emitter, and each emitter's bounds.
struct ParticleStateBytes
{
    std::vector<float> Floats;
    std::vector<std::uint32_t> Words;
    std::size_t Wanderers = 0;

    [[nodiscard]] bool BitwiseEqual(const ParticleStateBytes& other) const
    {
        return Words == other.Words && Floats.size() == other.Floats.size()
            && std::memcmp(Floats.data(), other.Floats.data(), Floats.size() * sizeof(float)) == 0;
    }
};

// Effects compiled from their authored `data` and resident in a real cache,
// beside a runtime that plays them: what every particle test starts from.
struct ParticleTestContent
{
    explicit ParticleTestContent(const ParticleLimits& limits = {})
        : Runtime(limits)
    {
        // Tests step in whole intervals; the clamp has its own test.
        Runtime.Settings.MaxStepSeconds = 1.0f;
    }

    static std::shared_ptr<ParticleEffect> Compile(std::string_view json)
    {
        const std::optional<JsonValue> data = JsonParse(json);
        EXPECT_TRUE(data.has_value()) << json;
        auto effect = std::make_shared<ParticleEffect>();
        std::vector<AssetRef> dependencies;
        std::string error;
        EXPECT_TRUE(data.has_value() && CompileParticleEffect(*data, *effect, dependencies, error)) << error;
        return effect;
    }

    DataAssetHandle Add(std::string path, std::string_view json)
    {
        return Effects.Register(path, std::string(kParticleEffectType), Compile(json));
    }

    DataAssetHandle AddFixture(std::string_view name) { return AddEffectOf("test/fixtures/content/assets", name); }

    // The authored `data` of a data asset the repository ships.
    static JsonValue ShippedData(const std::filesystem::path& file)
    {
        std::ifstream stream(std::filesystem::path(SENCHA_REPO_ROOT) / file);
        const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        const std::optional<JsonValue> document = JsonParse(text);
        const JsonValue* data = document.has_value() ? document->Find("data") : nullptr;
        EXPECT_NE(data, nullptr) << file;
        return data != nullptr ? *data : JsonValue{};
    }

    // An effect the repository ships, from its content root, resident under its asset path.
    DataAssetHandle AddEffectOf(std::string_view contentRoot, std::string_view name)
    {
        const JsonValue data = ShippedData(std::filesystem::path(contentRoot) / "effects" / (std::string(name) + ".sdata"));
        auto effect = std::make_shared<ParticleEffect>();
        std::vector<AssetRef> dependencies;
        std::string error;
        EXPECT_TRUE(CompileParticleEffect(data, *effect, dependencies, error)) << name << ": " << error;
        return Effects.Register(std::format("asset://effects/{}.sdata", name), std::string(kParticleEffectType),
                                std::move(effect));
    }

    void Reload(std::string_view path, std::string_view json)
    {
        EXPECT_TRUE(Effects.ReloadInPlace(path, kParticleEffectType, Compile(json)));
    }

    ParticleEffectHandle Emit(DataAssetHandle effect, Vec3d point = Vec3d::Zero(), std::uint64_t seed = 1,
                              Vec3d normal = Vec3d::Up())
    {
        EXPECT_TRUE(Runtime.Enqueue({ .Effect = effect, .Point = point, .Normal = normal, .Seed = seed }));
        Runtime.Update(Effects, 0.0);
        return Runtime.Started().empty() ? ParticleEffectHandle{} : Runtime.Started().back();
    }

    void Advance(double seconds) { Runtime.Update(Effects, seconds); }

    // An anchored instance, held unless `kind` says placed, placed by hand where
    // ParticleAnchoring would place it.
    ParticleEffectHandle Hold(DataAssetHandle effect, Vec3d at, std::uint64_t seed = 1,
                              ParticleSimulationSpace space = ParticleSimulationSpace::World,
                              ParticleInstanceKind kind = ParticleInstanceKind::Held)
    {
        EXPECT_TRUE(Runtime.Enqueue({ .Effect = effect, .Seed = seed, .Kind = kind, .Space = space,
                                      .Anchor = { .Entity = AnchorFor(kind, seed) } }));
        Runtime.Admit(Effects);
        const ParticleEffectHandle handle = Runtime.Started().empty() ? ParticleEffectHandle{} : Runtime.Started().back();
        Runtime.Place(handle, FrameAt(at), 0);
        Runtime.Advance(Effects, 0.0);
        return handle;
    }

    // Placed instances are found by their entity, so each seed stands for its own.
    static EntityId AnchorFor(ParticleInstanceKind kind, std::uint64_t seed)
    {
        const auto index = kind == ParticleInstanceKind::Placed ? static_cast<EntityIndex>(seed) : EntityIndex{ 1 };
        return EntityId{ index, 1 };
    }

    // One frame of a held instance placed at `at`, drawn from a pose of `serial`
    // (PresentationSample): a change of it is a jump.
    void Follow(ParticleEffectHandle effect, Vec3d at, double seconds, std::uint32_t serial = 0,
                Quatf rotation = Quatf::Identity())
    {
        Runtime.Admit(Effects);
        Runtime.Place(effect, FrameAt(at, rotation), serial);
        Runtime.Advance(Effects, seconds);
    }

    // One frame in which a held instance is not placed: its anchor is not drawn.
    void Hide(double seconds)
    {
        Runtime.Admit(Effects);
        Runtime.Advance(Effects, seconds);
    }

    static ParticleEmitterFrame FrameAt(Vec3d at, Quatf rotation = Quatf::Identity())
    {
        return { .Origin = at, .Rotation = rotation, .Axis = rotation.RotateVector(Vec3d::Up()) };
    }

    // A 90 degree perspective view from `from` toward `at`.
    static CameraRenderData CameraLooking(Vec3d from, Vec3d at, float aspect = 1.0f)
    {
        CameraRenderData camera;
        camera.Position = from;
        camera.View = Mat4::MakeLookAt(from, at, std::abs((at - from).Normalized().Y) > 0.99f ? Vec3d::Forward() : Vec3d::Up());
        camera.Projection = MakeVulkanPerspective(std::numbers::pi_v<float> / 2.0f, aspect, 0.1f, 2000.0f);
        camera.ViewProjection = camera.Projection * camera.View;
        camera.ViewFrustum = Frustum::FromViewProjection(camera.ViewProjection);
        return camera;
    }

    static ParticleViewer ViewerOf(const CameraRenderData& camera)
    {
        return { .View = camera.ViewFrustum, .Position = camera.Position };
    }

    // Every particle of every emitter, visited with its index into the pool's columns.
    template <typename Fn>
    void ForEachParticle(Fn&& visit) const
    {
        Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
            Runtime.ForEachRun(view.State, [&](std::size_t first, std::uint32_t count) {
                for (std::uint32_t i = 0; i < count; ++i)
                    visit(view, first + i);
            });
        });
    }

    [[nodiscard]] ParticleStateBytes StateBytes() const
    {
        ParticleStateBytes out;
        const ParticleColumnsView columns = Runtime.Blocks().Columns();
        Runtime.ForEachEmitter([&](const ParticleEmitterView& view) {
            const Aabb3d bounds = view.State.Bounds;
            out.Floats.insert(out.Floats.end(), { bounds.Min.X, bounds.Min.Y, bounds.Min.Z, bounds.Max.X, bounds.Max.Y,
                                                  bounds.Max.Z });
            out.Words.push_back(view.State.Count);
            if (view.Definition.Turbulence > 0.0f)
                out.Wanderers += view.State.Count;
            Runtime.ForEachRun(view.State, [&](std::size_t first, std::uint32_t count) {
                for (std::size_t p = first; p < first + count; ++p)
                {
                    out.Floats.insert(out.Floats.end(),
                                      { columns.PositionX[p], columns.PositionY[p], columns.PositionZ[p],
                                        columns.VelocityX[p], columns.VelocityY[p], columns.VelocityZ[p], columns.Age[p],
                                        columns.InverseLifetime[p], columns.RestAge[p] });
                    out.Words.push_back(columns.Seed[p]);
                    out.Words.push_back(columns.StartsStrip[p]);
                }
            });
        });
        return out;
    }

    DataAssetCache Effects;
    ParticleRuntime Runtime;
};
