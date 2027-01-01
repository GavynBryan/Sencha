#include "DecalFigure.h"
#include "MarkFigure.h"
#include "StillShot.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/Game.h>
#include <app/GameModule.h>
#include <app/RuntimeContent.h>
#include <assets/data/DataAssetLease.h>
#include <assets/runtime/RuntimeAssets.h>
#include <assets/static_mesh/MeshTriangles.h>
#include <assets/static_mesh/StaticMeshPrimitives.h>
#include <authored/VerbBindingCompiler.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <particles/ParticleEffect.h>
#include <assets/texture/TextureCache.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/UiTextureResidency.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <presentation/PresentationOwner.h>
#include <render/feature/UiRenderFeature.h>
#include <ecs/Query.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <render/StaticMeshComponent.h>
#include <render/outline/OutlineContributions.h>
#include <render/MaterialShaderCatalog.h>
#include <render/post/CrtEffect.h>
#include <render/post/PostEffectCatalog.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/post/PostEffectContributions.h>
#include <render/post/SubmergedEffect.h>
#include <shaders/kGoldenDisplaceFragSpv.h>
#include <shaders/kGoldenParamsEmitFragSpv.h>
#include <ui/UiService.h>
#include <world/ComponentRegistrar.h>
#include <camera/CameraExclusion.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <debug/DebugLines.h>
#include <ecs/World.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <world/identity/PersistentIdComponent.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZoneId.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

//=============================================================================
// The render host: what the golden-image comparison and the renderer A/B bench
// run a cooked level in.
//
// It is a game only in the sense that something has to be, and it is the
// smallest one that can produce a picture: it puts a camera at a fixed pose and
// registers clip playback, because a posed skinned mesh is one of the things
// the goldens watch. Everything else -- mounting content, loading the map --
// is the engine's, so this does not have to be a second runtime host the way
// the scene viewer it replaces was.
//
// The camera pose is part of the golden contract. Moving it changes every
// reference image, so it is a constant here rather than anything configurable.
//=============================================================================
namespace
{
constexpr Vec3d kCameraPosition{ 0.0f, 3.0f, 10.0f };

// A deterministic orbit for the A/B bench, keyed to rendered frames rather than
// to time. A capture compares frame N of one build against frame N of another,
// which only means something if frame N is the same view in both; a time-based
// orbit would move with whatever frame rate each build happened to achieve.
// It is a capture tool, not gameplay, and it is off unless the bench asks.
struct ScriptedCameraPathSystem
{
    ScriptedCameraPathSystem(const EntityId& camera, const bool& enabled)
        : Camera(camera)
        , Enabled(enabled)
    {
    }

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        if (!Enabled)
            return;
        LocalTransform* transform = ctx.Entities.TryGet<LocalTransform>(Camera);
        if (transform == nullptr)
            return;

        const double angle = static_cast<double>(FrameCounter) * kAngularStep;
        transform->Value.Position = Vec3d{
            static_cast<float>(std::cos(angle) * kRadius), kHeight,
            static_cast<float>(std::sin(angle) * kRadius) };
        const float yaw = static_cast<float>(angle) + kPi; // face the orbit center
        transform->Value.Rotation =
            Quatf::FromAxisAngle(Vec3d::Up(), yaw)
            * Quatf::FromAxisAngle(Vec3d::Right(), kPitch);
        ++FrameCounter;
    }

    const EntityId& Camera;
    const bool& Enabled;
    std::uint64_t FrameCounter = 0;

    static constexpr double kAngularStep = 0.012;
    static constexpr double kRadius = 8.0;
    static constexpr double kHeight = 3.0;
    static constexpr float kPitch = -0.35f;
    static constexpr float kPi = 3.14159265358979323846f;
};

// A fixed camera pose chosen from the command line for capturing stills of any
// level: "x,y,z,yaw,pitch", metres and degrees, yaw about up from -Z, then pitch.
struct CameraPose
{
    bool Set = false;
    Transform3f Pose{};
};

// Up to five numbers from "a,b,c,d,e", and how many there were.
[[nodiscard]] int ParseCommaSeparatedFloats(std::string text, std::array<float, 5>& values)
{
    std::ranges::replace(text, ',', ' ');
    return std::sscanf(text.c_str(), "%f %f %f %f %f", &values[0], &values[1], &values[2], &values[3], &values[4]);
}

[[nodiscard]] CameraPose ParseCameraPose(std::string text)
{
    std::array<float, 5> values{};
    if (ParseCommaSeparatedFloats(std::move(text), values) < 4)
        return {};
    const auto [x, y, z, yaw, pitch] = values;
    constexpr float kDegrees = 3.14159265358979323846f / 180.0f;
    CameraPose pose{ .Set = true };
    pose.Pose.Position = Vec3d{ x, y, z };
    pose.Pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), yaw * kDegrees)
                       * Quatf::FromAxisAngle(Vec3d::Right(), pitch * kDegrees);
    return pose;
}

[[nodiscard]] Vec3d ParseOrigin(std::string text)
{
    std::array<float, 5> values{};
    if (ParseCommaSeparatedFloats(std::move(text), values) < 3)
        return Vec3d::Zero();
    return Vec3d{ values[0], values[1], values[2] };
}

// The pose is measured from `Origin`, as the link figures are.
struct CameraPoseSystem
{
    CameraPoseSystem(const EntityId& camera, const CameraPose& pose, const Vec3d& origin)
        : Camera(camera)
        , Pose(pose)
        , Origin(origin)
    {
    }

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        if (!Pose.Set)
            return;
        Transform3f placed = Pose.Pose;
        placed.Position = Origin + placed.Position;
        if (LocalTransform* local = ctx.Entities.TryGet<LocalTransform>(Camera))
            local->Value = placed;
        if (WorldTransform* world = ctx.Entities.TryGet<WorldTransform>(Camera))
            world->Value = placed;
    }

    const EntityId& Camera;
    const CameraPose& Pose;
    const Vec3d& Origin;
};

// A texture the host shows where a document names `host:golden.picture`: the
// path a host takes to put pixels it chose at runtime into a document. Owned by
// the game, so the lease is let go before the asset stack is.
struct HostPicture
{
    std::string Path;
    AssetLease Texture;
    UiHostImageId Image = kInvalidUiHostImage;
    bool Shown = false;

    [[nodiscard]] bool HasArrived() const { return Path.empty() || Shown; }
};

}  // namespace

// Authored UI, hosted the way a game hosts it: the engine owns the service and
// drives its update, extraction and rendering, so a host only says which
// package to open and what it presents.
//
// It used to build its own UiService to prove a plain application could. The
// engine provides one now, and the document engine's interfaces are
// process-global, so a second would be refused -- which is the right answer: a
// host that wants authored UI asks the engine for it.
class UiHostSystem
{
public:
    UiHostSystem(Engine& engine, std::string packagePath, HostPicture& picture)
        : EnginePtr(&engine)
        , PackagePath(std::move(packagePath))
        , Picture(picture)
    {
    }

    void FrameUpdate(FrameUpdateContext&)
    {
        if (!Initialised)
            Initialise();

        // Where a game's controller would act on what the document asked for.
        // Drained every frame so the queue cannot grow unbounded, and drained
        // here -- before the engine updates the UI -- so a response published
        // in answer lands in the same frame.
        UiService* ui = EnginePtr->TryUi();
        if (ui == nullptr)
            return;
        for (const UiAction& action : ui->DrainActions())
            (void)action;
        PublishPicture();
    }

private:
    void Initialise()
    {
        // Once, and only once: a failed bring-up must not be retried every
        // frame, or the log becomes the failure.
        Initialised = true;

        UiService* ui = EnginePtr->TryUi();
        if (ui == nullptr || !ui->IsReady() || PackagePath.empty())
            return;

        const VkExtent2D extent = EnginePtr->Graphics().Frames.PrimarySwapchain().GetExtent();
        const UiSurfaceId surface =
            ui->CreateSurface("render_host", RenderExtent{ extent.width, extent.height });

        // Registered before the document that names it opens.
        if (!Picture.Path.empty())
        {
            Picture.Texture = EnginePtr->Content().Assets().Assets.LoadLease(Picture.Path, AssetType::Texture);
            Picture.Image = ui->SetHostImage("golden.picture", RenderExtent{ 64, 64 });
        }

        UiScreenDesc desc;
        desc.PackagePath = PackagePath;
        desc.ModelName = "golden";
        desc.Properties = { UiModelProperty{ "health", UiValue(0.0) } };
        desc.Actions = { "golden_ack" };

        Screen = ui->OpenScreen(surface, desc);
        if (!Screen.IsValid())
            return;

        // A fixed value, because a golden image has to be the same every run --
        // but published through the model rather than authored into the
        // document, so the capture is a statement about that whole path.
        (void)ui->SetValue(Screen, UiPropertyIdAt(0), UiValue(210.0));
    }

    // Once the texture is resident; a reload keeps its slot.
    void PublishPicture()
    {
        if (!Picture.Texture.IsValid())
            return;
        const BindlessImageIndex slot = EnginePtr->Content().Assets().Textures->GetBindlessIndex(
            TextureHandle::FromToken(Picture.Texture.OpaqueToken()));
        if (!slot.IsValid())
            return;
        EnginePtr->Graphics().MainRenderer.GetUiTextures().PublishHostImage(Picture.Image, slot);
        Picture.Shown = true;
    }

    Engine* EnginePtr = nullptr;
    std::string PackagePath;
    HostPicture& Picture;
    UiScreenHandle Screen;
    bool Initialised = false;
};

// A fixed figure on a debug-line channel, written once: a square outline in
// front of the camera that the scene can hide, and a cross over it that it
// cannot. What the debug-lines golden watches.
// Holds the post effects a golden scene asks for, at the weights it asks for.
struct PostEffectFigureSystem
{
    PostEffectFigureSystem(Engine& engine, const double& fade, const double& displace, const double& bloom,
                           const double& crt, const double& submerged, const PostEffectId& displaceEffect)
        : EnginePtr(&engine)
        , Fade(fade)
        , Displace(displace)
        , Bloom(bloom)
        , Crt(crt)
        , Submerged(submerged)
        , DisplaceEffect(displaceEffect)
    {
    }

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        if (!Writer.IsValid())
            Writer = RegisterPresentationWriter(ctx.Entities, "render_host.post");
        const auto hold = [&](PostEffectId effect, double weight, std::array<float, kPostEffectParamCount> params) {
            PostEffectContribution contribution;
            contribution.Owner = PresentationOwner{ .Writer = Writer, .Holder = {} };
            contribution.Weight = static_cast<float>(weight);
            contribution.Lifetime = PostEffectLifetime::Session;
            contribution.Params = params;
            SetPostEffect(ctx.Entities, effect, contribution);
        };
        hold(EnginePtr->PostEffects().Find("sencha.fade"), Fade, {});
        hold(DisplaceEffect, Displace, {});
        hold(EnginePtr->PostEffects().Find("sencha.bloom"), Bloom, { 0.6f, 1.0f, 1.0f });
        hold(EnginePtr->PostEffects().Find(kCrtEffectName), Crt, CrtEffectParams{}.ToParams());
        // Two metres under, and still: a sway follows the wall clock, which no reference could hold.
        const SubmergedEffectParams fluid{ .FogColor = { 0.015f, 0.13f, 0.15f }, .FogDensity = 0.3f, .Depth = 2.0f };
        hold(EnginePtr->PostEffects().Find(kSubmergedEffectName), Submerged, fluid.ToParams());
    }

    Engine* EnginePtr = nullptr;
    const double& Fade;
    const double& Displace;
    const double& Bloom;
    const double& Crt;
    const double& Submerged;
    const PostEffectId& DisplaceEffect;
    PresentationWriterId Writer;
};

// Outlines what the outline goldens place: left of x = -2.5 in one style, the rest
// in a higher-priority one, and nothing nearer the camera than z = 1, so a wall
// there is what occludes. Applies to every mesh in the frame, skinned too.
struct OutlineFigureSystem
{
    explicit OutlineFigureSystem(const bool& enabled) : Enabled(enabled) {}

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        World& world = ctx.Entities;
        if (!Enabled)
            return;
        if (!Writer.IsValid())
        {
            Writer = RegisterPresentationWriter(world, "render_host.outline");
            Left = RegisterOutlineStyle(world, "left", { .Color = Vec<3>(1.0f, 0.8f, 0.1f), .WidthDp = 3.0f, .Priority = 1 });
            Right = RegisterOutlineStyle(world, "right", { .Color = Vec<3>(0.1f, 0.9f, 1.0f), .WidthDp = 3.0f, .Priority = 2 });
            Meshes.emplace(world);
            Skinned.emplace(world);
        }
        const auto outline = [&](EntityId entity, const Transform3f& pose) {
            if (pose.Position.Z > 1.0f)
                return;
            SetOutline(world, entity, OutlineContribution{ .Owner = { .Writer = Writer, .Holder = {} },
                                                           .Style = pose.Position.X < -2.5f ? Left : Right });
        };
        Meshes->ForEachChunk([&](auto& view) {
            const auto poses = view.template Read<WorldTransform>();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
                outline(view.Entity(i), poses[i].Value);
        });
        Skinned->ForEachChunk([&](auto& view) {
            const auto poses = view.template Read<WorldTransform>();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
                outline(view.Entity(i), poses[i].Value);
        });
    }

    const bool& Enabled;
    PresentationWriterId Writer;
    OutlineStyleId Left;
    OutlineStyleId Right;
    std::optional<Query<Read<WorldTransform>, Read<StaticMeshComponent>>> Meshes;
    std::optional<Query<Read<WorldTransform>, Read<SkinnedMeshComponent>>> Skinned;
};

struct DebugLineFigureSystem
{
    explicit DebugLineFigureSystem(const bool& enabled)
        : Enabled(enabled)
    {
    }

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        if (!Enabled || Drawn)
            return;
        if (!ctx.Entities.HasResource<DebugLineChannels>())
            ctx.Entities.AddResource<DebugLineChannels>();
        DebugLineChannels& channels = ctx.Entities.GetResource<DebugLineChannels>();
        DebugLineList& lines = channels.Lines(channels.Channel("render_host"));
        const Vec4 green{ 0.1f, 0.9f, 0.2f, 1.0f };
        const Vec4 magenta{ 0.9f, 0.1f, 0.8f, 1.0f };
        const Vec3d corners[4]{ { -2.0f, 1.0f, 0.0f }, { 2.0f, 1.0f, 0.0f }, { 2.0f, 4.0f, 0.0f },
                                { -2.0f, 4.0f, 0.0f } };
        for (int i = 0; i < 4; ++i)
            lines.AddTested(corners[i], corners[(i + 1) % 4], green);
        AppendMarker(lines, Vec3d{ 0.0f, 2.5f, 0.0f }, 2.0f, magenta);
        Drawn = true;
    }

    const bool& Enabled;
    bool Drawn = false;
};

// The particle goldens' figure: one still effect spawned through vfx.emit once resident.
// The game owns the lease, so it is let go before the asset stack is.
struct ParticleFigure
{
    std::string Path;
    // Where the effect is emitted, and which way its cones face (up when empty), as JSON arrays.
    std::string Point = "[-0.5, 2.4, 5]";
    std::string Normal;
    std::optional<DataAssetLease<ParticleEffect>> Effect;
    bool Loaded = false;
    bool Emitted = false;

    [[nodiscard]] bool HasArrived() const { return Path.empty() || Loaded; }
};

// Counted from the scene's arrival, as the picture's frame is, so the two are always as many frames apart.
constexpr std::uint64_t kParticleFigureFrame = 30;

struct ParticleFigureSystem
{
    ParticleFigureSystem(Engine& engine, ParticleFigure& figure, const std::uint64_t& framesSinceArrival)
        : EnginePtr(&engine)
        , Figure(figure)
        , FramesSinceArrival(framesSinceArrival)
    {
    }

    // Reads the count with this frame in it.
    static void Order(SystemOrder& order) { order.After<StillShotSystem>(); }

    void FrameUpdate(FrameUpdateContext& ctx)
    {
        if (Figure.Path.empty() || Figure.Emitted)
            return;
        if (!Figure.Effect.has_value())
            Figure.Effect.emplace(Figure.Path, kParticleEffectType);
        RuntimeContent& content = EnginePtr->Content();
        VerbDispatcher* verbs = EnginePtr->TryVerbs();
        if (Figure.Effect->Get(content.Assets().Assets, content.Assets().DataAssets) == nullptr || verbs == nullptr)
            return;
        Figure.Loaded = true;
        if (FramesSinceArrival < kParticleFigureFrame)
            return;

        VerbBindingDesc desc;
        desc.Key = "render_host.particles";
        desc.KeyId = MakeVerbBindingKey(desc.Key);
        desc.VerbName = "vfx.emit";
        desc.Arguments.push_back(
            { .Key = "effect", .Source = VerbArgumentSource::DataAsset, .Literal = {}, .Text = Figure.Path });
        desc.Arguments.push_back(
            { .Key = "point", .Source = VerbArgumentSource::Literal, .Literal = JsonParse(Figure.Point).value_or(JsonValue{}), .Text = {} });
        desc.Arguments.push_back(
            { .Key = "seed", .Source = VerbArgumentSource::Literal, .Literal = JsonValue(11.0), .Text = {} });
        if (!Figure.Normal.empty())
            desc.Arguments.push_back({ .Key = "normal",
                                       .Source = VerbArgumentSource::Literal,
                                       .Literal = JsonParse(Figure.Normal).value_or(JsonValue{}),
                                       .Text = {} });
        CompiledVerbBinding binding;
        std::vector<std::string> errors;
        Figure.Emitted = true;
        if (CompileVerbBinding(desc, MakeVerbBindingEnvironment(ctx.Entities), binding, errors))
            (void)verbs->Invoke(binding, {});
    }

    Engine* EnginePtr;
    ParticleFigure& Figure;
    const std::uint64_t& FramesSinceArrival;
};

// The linked-view goldens' figures: apertures in the level's zone joined by
// same-zone links, made once the level is resident, so any golden level can
// carry one. Each figure is a fixed list of poses; a figure's name says which.
struct LinkFigureEnd
{
    Vec3d Position;
    float YawDegrees = 0.0f;
    float PitchDegrees = 0.0f;
};

// Both ends of a link are one size.
struct LinkFigureLink
{
    LinkFigureEnd A;
    LinkFigureEnd B;
    Vec2d Half{ 1.5f, 1.2f };
    bool CarriesLiveLight = false;
};

// Built for levels/golden_linked_views; its layout, and what each figure would
// show were its claim broken, are written beside the goldens.
constexpr LinkFigureEnd kInTheOpening{ Vec3d{ 0.0f, 2.0f, 4.2f }, 180.0f };
constexpr LinkFigureEnd kIntoRoomB{ Vec3d{ 40.0f, 2.0f, 6.0f }, 0.0f };
// Flat on the solid wall's back face, facing -Z, with nothing cut out behind it.
constexpr LinkFigureEnd kFlatOnTheWall{ Vec3d{ 3.75f, 2.0f, 4.0f }, 0.0f };
// Its back to the eyes of the figures in the open.
constexpr LinkFigureEnd kFacingAway{ Vec3d{ 60.0f, 60.0f, 0.0f }, -90.0f };

std::vector<LinkFigureLink> CarryingLiveLight(std::vector<LinkFigureLink> links)
{
    for (LinkFigureLink& link : links)
        link.CarriesLiveLight = true;
    return links;
}

std::vector<LinkFigureLink> LinksOfFigure(std::string_view name)
{
    if (name == "head_on" || name == "lifecycle")
        return { { kInTheOpening, kIntoRoomB } };
    // head_on carrying room A's light through to room B.
    if (name == "light_through" || name == "light_shadows" || name == "light_blocked" || name == "shadow_light_image")
        return CarryingLiveLight(LinksOfFigure("head_on"));
    if (name == "light_flush")
        return CarryingLiveLight(LinksOfFigure("flush"));
    // Turned 40 degrees from head on, so the carried eye turns with it; seen from
    // the camera about 77 degrees off its normal.
    if (name == "oblique")
        return { { { Vec3d{ -2.6f, 2.0f, 6.5f }, 140.0f }, kIntoRoomB } };
    // Turned 115 degrees from head on; about 80 degrees off its normal from the
    // camera at (0, 3, 10), 10 degrees from edge-on.
    if (name == "grazing")
        return { { { Vec3d{ 2.5f, 2.0f, 6.5f }, 65.0f }, kIntoRoomB } };
    if (name == "one_pixel")
        return { { { Vec3d{ 0.0f, 3.6f, 4.25f }, 180.0f }, kIntoRoomB, Vec2d{ 0.004f, 0.004f } } };
    if (name == "full_screen")
        return { { { Vec3d{ 0.0f, 3.0f, 9.6f }, 180.0f }, kIntoRoomB, Vec2d{ 3.0f, 2.0f } } };
    if (name == "exit_plane")
        return { { kInTheOpening, { Vec3d{ 40.0f, 2.0f, 9.602f }, 0.0f } } };
    if (name == "link_through_link")
        return { { kInTheOpening, kIntoRoomB },
                 { { Vec3d{ 37.0f, 1.6f, -3.0f }, 180.0f }, { Vec3d{ 0.0f, 0.3f, -6.0f }, 0.0f }, Vec2d{ 0.7f, 0.7f } } };
    // The opening's end and one 6.8 m behind the camera facing it: a corridor of views,
    // each level 6.8 m farther back down room A than the last.
    if (name == "corridor")
        return { { kInTheOpening, { Vec3d{ 0.0f, 2.0f, 11.0f }, 0.0f } } };
    if (name == "particles")
        return { { kInTheOpening, kIntoRoomB } };
    if (name == "far_shadow")
        return { { kInTheOpening, { Vec3d{ 40.0f, 4.5f, 6.0f }, 0.0f, -35.0f } } };
    if (name == "flush")
        return { { kFlatOnTheWall, kIntoRoomB } };
    if (name == "straddle_head_on" || name == "straddle_leaning" || name == "clear_of_head_on" || name == "own_body_head_on")
        return LinksOfFigure("head_on");
    // The far end stands free in room A right of the opening, facing the camera.
    if (name == "own_body_exit_in_sight")
        return { { kInTheOpening, { Vec3d{ 3.4f, 2.0f, 5.5f }, 180.0f } } };
    if (name == "straddle_oblique")
        return LinksOfFigure("oblique");
    // Built for levels/golden_linked_arch: at the back of the arch's metre-deep vault,
    // its rectangle enclosing the arch, joined to an end out in the open.
    if (name == "arch")
        return { { { Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f }, { Vec3d{ 0.0f, 1.5f, -5.0f }, 0.0f }, Vec2d{ 1.0f, 1.5f } } };
    // Built for levels/golden_linked_far: flat on two walls, each over 200 m from the origin.
    if (name == "flush_far")
        return { { { Vec3d{ 212.0f, 1.3f, -58.4f }, 90.0f }, { Vec3d{ -180.0f, 1.3f, 141.2f }, -90.0f },
                   Vec2d{ 1.0f, 1.3f } } };
    if (name == "straddle_flush")
        return LinksOfFigure("flush");
    // High over the level, where nothing but the figure's own wall is in sight, and turned and
    // tilted so that no coordinate of the wall is exact.
    if (name == "free_wall" || name == "free_wall_proud" || name == "free_wall_sunk")
        return { { { Vec3d{ 0.37f, 60.3f, -0.83f }, 163.0f, -11.0f }, kFacingAway, Vec2d{ 10.0f, 6.0f } } };
    // The same 2 km from the origin.
    if (name == "free_wall_far_out")
        return { { { Vec3d{ 1413.7f, 60.3f, -1414.9f }, 143.0f, -23.0f }, kFacingAway, Vec2d{ 2.0f, 1.5f } } };
    return {};
}

// A solid wall with its face in the plane of its link's first end and nothing cut out behind it,
// its middle `Aside` from the end's along the face and its face `InFront` of the plane, metres
// toward the end's front.
struct WallPlacement
{
    Vec2d Size;
    Vec2d Aside;
    float InFront = 0.0f;
};

std::optional<WallPlacement> WallOfFigure(std::string_view name)
{
    if (name == "free_wall")
        return WallPlacement{ Vec2d{ 43.7f, 21.3f }, Vec2d{ 3.1f, 1.7f } };
    if (name == "free_wall_proud")
        return WallPlacement{ Vec2d{ 43.7f, 21.3f }, Vec2d{ 3.1f, 1.7f }, 0.0005f };
    if (name == "free_wall_sunk")
        return WallPlacement{ Vec2d{ 43.7f, 21.3f }, Vec2d{ 3.1f, 1.7f }, -0.0005f };
    if (name == "free_wall_far_out")
        return WallPlacement{ Vec2d{ 17.3f, 9.1f }, Vec2d{ 2.3f, 1.1f } };
    return std::nullopt;
}

struct BoxPlacement
{
    Vec3d Centre;
    Vec3d Size;
};

enum class FigureLightKind : std::uint8_t
{
    Point,
    // Looking along its pose's forward, -Z turned by the yaw and pitch.
    Spot,
};

// The figures of shadows: boxes to cast them, and the only light there is.
struct LightShadowPlacement
{
    std::vector<BoxPlacement> Boxes;
    LinkFigureEnd Light;
    FigureLightKind Kind = FigureLightKind::Point;
};

// The shadow twins' ground, wide enough to fill the view below the horizon.
constexpr BoxPlacement kTwinFloor{ Vec3d{ 0.0f, -0.05f, 0.0f }, Vec3d{ 200.0f, 0.1f, 200.0f } };

std::optional<LightShadowPlacement> LightShadowsOfFigure(std::string_view name)
{
    constexpr LinkFigureEnd kBeforeTheOpening{ Vec3d{ 0.0f, 4.5f, 7.5f } };
    // A post between the light and the opening, and a crate on room B's floor.
    if (name == "light_shadows")
        return LightShadowPlacement{ { { Vec3d{ 0.75f, 1.8f, 5.2f }, Vec3d{ 0.3f, 3.6f, 0.3f } },
                                       { Vec3d{ 40.75f, 0.3f, 4.4f }, Vec3d{ 0.6f, 0.6f, 0.6f } } },
                                     kBeforeTheOpening };
    // A wall between the light and all of the opening but a strip at its right.
    if (name == "light_blocked")
        return LightShadowPlacement{ { { Vec3d{ -1.6f, 2.5f, 5.4f }, Vec3d{ 3.8f, 5.0f, 0.2f } } }, kBeforeTheOpening };
    // A light on the side of the solid wall the end lies on, and a post before it.
    if (name == "light_flush")
        return LightShadowPlacement{ { { Vec3d{ 3.2f, 1.6f, 3.0f }, Vec3d{ 0.2f, 3.2f, 0.2f } } },
                                     LinkFigureEnd{ Vec3d{ 3.75f, 3.6f, 1.6f } } };
    // The shadow twins, drawn at render_host.origin and again kilometres from it: docs/renderer/shadows.md,
    // "Far from the origin". A post and a crate on the floor, under a light of each kind.
    const std::vector<BoxPlacement> postAndCrate{ kTwinFloor,
                                                  { Vec3d{ 0.6f, 1.0f, -1.7f }, Vec3d{ 0.3f, 2.0f, 0.3f } },
                                                  { Vec3d{ -1.2f, 0.3f, -3.0f }, Vec3d{ 0.6f, 0.6f, 0.6f } } };
    if (name == "shadow_spot")
        return LightShadowPlacement{ postAndCrate, LinkFigureEnd{ Vec3d{ 0.0f, 4.0f, 1.0f }, 0.0f, -60.0f },
                                     FigureLightKind::Spot };
    if (name == "shadow_point")
        return LightShadowPlacement{ postAndCrate, LinkFigureEnd{ Vec3d{ 0.3f, 3.0f, -0.4f } } };
    // light_shadows on the twins' floor instead of the level's rooms.
    if (name == "shadow_light_image")
    {
        LightShadowPlacement placement = *LightShadowsOfFigure("light_shadows");
        placement.Boxes.push_back(kTwinFloor);
        return placement;
    }
    return std::nullopt;
}

// The straddle figures' mover: a cube placed into its link's first end so a part of
// it reaches through, turned so the cut crosses its faces.
struct StraddlePlacement
{
    Vec3d Position;
    float YawDegrees = 0.0f;
    // The camera excludes the cube, as a first-person camera excludes its own body.
    bool CamerasOwnBody = false;
};

std::optional<StraddlePlacement> StraddleOfFigure(std::string_view name)
{
    if (name == "straddle_head_on" || name == "straddle_leaning")
        return StraddlePlacement{ Vec3d{ 0.3f, 1.6f, 4.5f }, 30.0f };
    if (name == "own_body_head_on" || name == "own_body_exit_in_sight")
        return StraddlePlacement{ Vec3d{ 0.3f, 1.6f, 4.5f }, 30.0f, true };
    // The same cube 1.3 m in front, within the reach but not through: the bench's control.
    if (name == "clear_of_head_on")
        return StraddlePlacement{ Vec3d{ 0.3f, 1.6f, 5.5f }, 30.0f };
    // 0.3 m in front of the oblique end, along its normal.
    if (name == "straddle_oblique")
        return StraddlePlacement{ Vec3d{ -2.793f, 1.6f, 6.73f }, 165.0f };
    // 0.3 m in front of the end flat on the wall.
    if (name == "straddle_flush")
        return StraddlePlacement{ Vec3d{ 3.75f, 1.6f, 3.7f }, 30.0f };
    return std::nullopt;
}

// A material the level's brushes keep resident.
constexpr std::string_view kFigureBoxMaterial = "asset://materials/dev/blue.smat";

struct LinkFigure
{
    std::string Name;
    bool Placed = false;
    std::vector<EntityId> Entities;
    std::uint64_t FramesPlaced = 0;
    // The unit cube the figures' boxes draw, held until shutdown.
    StaticMeshHandle CubeMesh;
    MaterialSetHandle CubeMaterials;
    // Point lights shared out between the two ends of the figure's first link.
    int LightCount = 0;
    float LightRange = 6.0f;
    bool EveryLinkCarriesLiveLight = false;

    [[nodiscard]] bool HasArrived() const { return Name.empty() || Placed; }
};

// Every position of a figure is measured from `Origin`.
struct LinkFigureSystem
{
    LinkFigureSystem(Engine& engine, const EntityId& camera, LinkFigure& figure, const Vec3d& origin)
        : EnginePtr(&engine)
        , Camera(camera)
        , Figure(figure)
        , Origin(origin)
    {
    }

    void FrameUpdate(FrameUpdateContext&)
    {
        if (Figure.Name.empty())
            return;
        if (Figure.Placed)
        {
            if (Figure.Name == "lifecycle")
                StepLifecycle(++Figure.FramesPlaced);
            if (Figure.Name == "straddle_leaning")
                HoldLean(EnginePtr->World().Entities(), Figure.Entities.back());
            return;
        }
        PlaceFigure();
    }

    // Keeps `body` part way through turning upright after a tilted link.
    void HoldLean(World& world, EntityId body)
    {
        WorldTransformHistory& history = *world.TryGet<WorldTransformHistory>(body);
        history.Stance = DrawnStance::Righting;
        history.Lean = { .Offset = Vec3d{ 0.0f, -0.2f, 0.0f },
                         .Turn = Quatf::FromAxisAngle(Vec3d::Forward(), 40.0f * kDegrees) };
    }

    // Changes a live view's scale and cap, then takes its link away and puts it
    // back, all before the capture frame. What the capture shows is head_on at
    // half scale; what the run proves is that nothing on the way faults.
    void StepLifecycle(std::uint64_t frame)
    {
        ConsoleRegistry& console = EnginePtr->Console().Registry();
        const auto set = [&](const char* name, double value) {
            (void)console.SetCVar(name, value, { .Description = "render_host lifecycle" }, ConsolePhase::EngineReady, true);
        };
        World& world = EnginePtr->World().Entities();
        switch (frame)
        {
        case 20: set("render.linked_views.scale", 0.5); break;
        case 40: set("render.linked_views.max", 0.0); break;
        case 60: set("render.linked_views.max", 2.0); break;
        case 70:
            for (const EntityId entity : Figure.Entities)
                if (world.IsAlive(entity))
                    world.DestroyEntity(entity);
            Figure.Entities.clear();
            break;
        case 90:
            Figure.Placed = false;
            PlaceFigure();
            break;
        default: break;
        }
    }

    void PlaceFigure()
    {
        RuntimeWorld& runtime = EnginePtr->World();
        const RuntimeZoneRecord* zone = runtime.FindZone(kSceneLevelZone);
        if (zone == nullptr)
            return;
        World& world = runtime.Entities();
        std::uint64_t nextAperture = kFirstAperture;
        std::uint64_t nextLink = kFirstLink;
        for (const LinkFigureLink& link : LinksOfFigure(Figure.Name))
        {
            WorldLink record;
            record.Id = LinkId{ nextLink++ };
            record.ZoneA = kSceneLevelZone;
            record.ZoneB = kSceneLevelZone;
            record.EndpointA.Target = Place(world, zone->Partition, link.A, link.Half, nextAperture++);
            record.EndpointB.Target = Place(world, zone->Partition, link.B, link.Half, nextAperture++);
            record.CarriesLiveLight = link.CarriesLiveLight || Figure.EveryLinkCarriesLiveLight;
            const EntityId entity = world.CreateEntity(PersistentStoragePartition);
            world.AddComponent<WorldLink>(entity, record);
            Figure.Entities.push_back(entity);
        }
        if (const std::optional<StraddlePlacement> straddle = StraddleOfFigure(Figure.Name))
            PlaceStraddlingBox(world, zone->Partition, *straddle);
        if (const std::optional<WallPlacement> wall = WallOfFigure(Figure.Name))
            PlaceWall(world, zone->Partition, PoseOf(LinksOfFigure(Figure.Name).front().A), *wall);
        if (const std::optional<LightShadowPlacement> shadows = LightShadowsOfFigure(Figure.Name))
            PlaceLightShadows(world, zone->Partition, *shadows);
        PlaceLights(world, zone->Partition);
        Figure.Placed = true;
    }

    // Eight abreast, half a metre apart, in rows that start a metre in front of each end.
    void PlaceLights(World& world, StoragePartitionId partition)
    {
        const std::vector<LinkFigureLink> links = LinksOfFigure(Figure.Name);
        if (links.empty())
            return;
        constexpr int kAbreast = 8;
        constexpr float kSpacing = 0.5f;
        for (int index = 0; index < Figure.LightCount; ++index)
        {
            const LinkFigureEnd& end = index % 2 == 0 ? links.front().A : links.front().B;
            const int indexAtEnd = index / 2;
            const float across = (static_cast<float>(indexAtEnd % kAbreast) - 0.5f * (kAbreast - 1)) * kSpacing;
            const float inFront = 1.0f + static_cast<float>(indexAtEnd / kAbreast) * kSpacing;
            Transform3f pose;
            pose.Position = PoseOf(end).TransformPoint(Vec3d{ across, 0.0f, -inFront });
            const EntityId light = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(light, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(light, WorldTransform{ pose });
            world.AddComponent<PointLightComponent>(light, PointLightComponent{ .Intensity = 0.5f, .Range = Figure.LightRange });
            Figure.Entities.push_back(light);
        }
    }

    void PlaceLightShadows(World& world, StoragePartitionId partition, const LightShadowPlacement& placement)
    {
        for (const BoxPlacement& box : placement.Boxes)
            PlaceLevelBox(world, partition, Transform3f{ Origin + box.Centre, Quatf::Identity(), box.Size });
        Query<Write<PointLightComponent>> levelLights(world);
        levelLights.ForEachChunk([](auto& view) {
            for (PointLightComponent& light : view.template Write<PointLightComponent>())
                light.Enabled = false;
        });
        const Transform3f pose = PoseOf(placement.Light);
        const EntityId light = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(light, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(light, WorldTransform{ pose });
        switch (placement.Kind)
        {
        case FigureLightKind::Point:
            world.AddComponent<PointLightComponent>(
                light, PointLightComponent{ .Intensity = 12.0f, .Range = 14.0f, .CastShadows = true });
            break;
        case FigureLightKind::Spot:
            world.AddComponent<SpotLightComponent>(
                light, SpotLightComponent{ .Intensity = 12.0f, .Range = 10.0f, .CastShadows = true });
            break;
        }
        Figure.Entities.push_back(light);
    }

    // Level geometry: a mesh with no history, which nothing carries through a link.
    void PlaceLevelBox(World& world, StoragePartitionId partition, const Transform3f& pose)
    {
        const EntityId box = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(box, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(box, WorldTransform{ pose });
        Figure.Entities.push_back(box);
        DrawAsCube(world, box);
    }

    void PlaceWall(World& world, StoragePartitionId partition, const Transform3f& end, const WallPlacement& placement)
    {
        constexpr float kThickness = 0.3f;
        Transform3f pose = end;
        pose.Position =
            end.TransformPoint(Vec3d{ placement.Aside.X, placement.Aside.Y, 0.5f * kThickness - placement.InFront });
        pose.Scale = Vec3d{ placement.Size.X, placement.Size.Y, kThickness };
        PlaceLevelBox(world, partition, pose);
    }

    // A cube on a root with pose history, which is what a mover is.
    void PlaceStraddlingBox(World& world, StoragePartitionId partition, const StraddlePlacement& placement)
    {
        const EntityId mover = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(mover, LocalTransform{});
        world.AddComponent<WorldTransform>(mover, WorldTransform{});
        DrawAsCube(world, mover);
        PlaceSpawnedRoot(world, mover, Origin + placement.Position,
                         Quatf::FromAxisAngle(Vec3d::Up(), placement.YawDegrees * kDegrees));
        Figure.Entities.push_back(mover);
        if (placement.CamerasOwnBody)
            world.AddComponent<CameraExclusion>(Camera, CameraExclusion{ mover });
    }

    void DrawAsCube(World& world, EntityId entity)
    {
        RuntimeAssets& assets = EnginePtr->Content().Assets();
        const MaterialHandle material = assets.Materials.Find(kFigureBoxMaterial);
        if (!material.IsValid() || assets.StaticMeshes == nullptr)
        {
            EnginePtr->Logging().GetLogger<LinkFigureSystem>().Error("render_host: no {} resident to draw the box of '{}'",
                                                                     kFigureBoxMaterial, Figure.Name);
            return;
        }
        if (!Figure.CubeMesh.IsValid())
        {
            const MeshGeometry cube = StaticMeshPrimitives::BuildCube(1.0f);
            Figure.CubeMesh = assets.StaticMeshes->CreateFromData("render_host/figure_cube", cube, MeshTriangles(cube));
            Figure.CubeMaterials = assets.MaterialSets.Acquire(std::span(&material, 1));
        }
        world.AddComponent<StaticMeshComponent>(
            entity, StaticMeshComponent{ .Mesh = Figure.CubeMesh, .Materials = Figure.CubeMaterials });
    }

    Transform3f PoseOf(const LinkFigureEnd& end) const
    {
        Transform3f pose;
        pose.Position = Origin + end.Position;
        pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), end.YawDegrees * kDegrees)
                      * Quatf::FromAxisAngle(Vec3d::Right(), end.PitchDegrees * kDegrees);
        return pose;
    }

    PersistentEntityId Place(World& world, StoragePartitionId partition, const LinkFigureEnd& end, Vec2d half,
                             std::uint64_t id)
    {
        const Transform3f pose = PoseOf(end);
        const EntityId entity = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        world.AddComponent<LinkAperture>(entity, LinkAperture{ half });
        world.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ PersistentEntityId{ id } });
        Figure.Entities.push_back(entity);
        return PersistentEntityId{ id };
    }

    static constexpr std::uint64_t kFirstAperture = 0x7E571100;
    static constexpr std::uint64_t kFirstLink = 0x7E570001;
    static constexpr float kDegrees = 3.14159265358979323846f / 180.0f;

    Engine* EnginePtr;
    const EntityId& Camera;
    LinkFigure& Figure;
    const Vec3d& Origin;
};

class RenderHostGame final : public Game
{
public:
    void OnRegisterComponents(ComponentRegistrar&) override {}

    // The behavior the golden rig plays; the one name this host declares.
    void OnRegisterVocabulary(World& world) override
    {
        if (GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
            (void)tags->RegisterTag("Anim.Golden.Hold");
    }

    void OnStart(GameStartupContext&) override
    {
        Engine& engine = GetEngine();
        World& world = engine.World().Entities();

        Transform3f transform;
        transform.Position = kCameraPosition;

        Camera = world.CreateEntity(PersistentStoragePartition);
        world.AddComponent<LocalTransform>(Camera, LocalTransform{ transform });
        world.AddComponent<WorldTransform>(Camera, WorldTransform{ transform });
        world.AddComponent<CameraComponent>(Camera, CameraComponent{});
        world.GetResource<ActiveCameraService>().SetActive(Camera);

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.camera.scripted",
            .Owner = "render_host",
            .Type = CVarType::Bool,
            .DefaultValue = false,
            .CurrentValue = false,
            .Flags = CVarFlags::Transient,
            .Help = "Drive the camera along a fixed deterministic orbit, so a "
                    "run renders an identical view sequence.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                ScriptedCamera = std::get<bool>(ctx.NewValue);
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.camera.pose",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Hold the camera at \"x,y,z,yaw,pitch\" (metres, degrees; yaw about up from -Z) instead of "
                    "the golden pose, for stills of any level. Empty keeps the golden pose.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Pose = ParseCameraPose(std::get<std::string>(ctx.NewValue)); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.origin",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Where render_host.camera.pose and render_host.link's figure are measured from, \"x,y,z\" in metres, "
                    "so one figure can be drawn far from the origin. Empty is the origin.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Origin = ParseOrigin(std::get<std::string>(ctx.NewValue)); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.debug_lines",
            .Owner = "render_host",
            .Type = CVarType::Bool,
            .DefaultValue = false,
            .CurrentValue = false,
            .Flags = CVarFlags::Transient,
            .Help = "Draw a fixed figure through the debug-line channels.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                DebugLineFigure = std::get<bool>(ctx.NewValue);
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.outline",
            .Owner = "render_host",
            .Type = CVarType::Bool,
            .DefaultValue = false,
            .CurrentValue = false,
            .Flags = CVarFlags::Transient,
            .Help = "Outline the scene's meshes, for the outline goldens.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { OutlineFigure = std::get<bool>(ctx.NewValue); },
        });
        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.post.fade",
            .Owner = "render_host",
            .Type = CVarType::Double,
            .DefaultValue = 0.0,
            .CurrentValue = 0.0,
            .Flags = CVarFlags::Transient,
            .Help = "Weight of the engine's fade effect, for the post effect goldens.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { PostFade = std::get<double>(ctx.NewValue); },
        });
        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.post.displace",
            .Owner = "render_host",
            .Type = CVarType::Double,
            .DefaultValue = 0.0,
            .CurrentValue = 0.0,
            .Flags = CVarFlags::Transient,
            .Help = "Weight of the test displacement effect, for the post effect goldens.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { PostDisplace = std::get<double>(ctx.NewValue); },
        });
        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.post.bloom",
            .Owner = "render_host",
            .Type = CVarType::Double,
            .DefaultValue = 0.0,
            .CurrentValue = 0.0,
            .Flags = CVarFlags::Transient,
            .Help = "Weight of the engine's bloom, for the post effect goldens.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { PostBloom = std::get<double>(ctx.NewValue); },
        });
        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.post.crt",
            .Owner = "render_host",
            .Type = CVarType::Double,
            .DefaultValue = 0.0,
            .CurrentValue = 0.0,
            .Flags = CVarFlags::Transient,
            .Help = "Weight of the engine's CRT screen effect, for the post effect goldens.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { PostCrt = std::get<double>(ctx.NewValue); },
        });
        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.post.submerged",
            .Owner = "render_host",
            .Type = CVarType::Double,
            .DefaultValue = 0.0,
            .CurrentValue = 0.0,
            .Flags = CVarFlags::Transient,
            .Help = "Weight of the engine's submerged effect, for the post effect goldens.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { PostSubmerged = std::get<double>(ctx.NewValue); },
        });
        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.ui",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Authored UI package to open over the scene "
                    "(\"asset://ui/golden.rml\"). Empty draws no UI.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                UiPackagePath = std::get<std::string>(ctx.NewValue);
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.particles",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "A particle effect emitted once in front of the camera once it is resident "
                    "(\"asset://effects/golden_particles.sdata\"). Empty emits none.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                Particles.Path = std::get<std::string>(ctx.NewValue);
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.particles.point",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string("[-0.5, 2.4, 5]"),
            .CurrentValue = std::string("[-0.5, 2.4, 5]"),
            .Flags = CVarFlags::Transient,
            .Help = "Where render_host.particles emits, a JSON array of three numbers.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Particles.Point = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.particles.normal",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Which way render_host.particles' cones face, a JSON array of three numbers; up when empty.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Particles.Normal = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.link",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "A linked-view figure placed in the level once it is resident (head_on, oblique, grazing, "
                    "one_pixel, full_screen, exit_plane, link_through_link, corridor, particles, far_shadow, lifecycle, flush, "
                    "straddle_head_on, straddle_leaning, straddle_oblique, clear_of_head_on, own_body_head_on, own_body_exit_in_sight, arch, "
                    "light_through, light_shadows, light_blocked, light_flush, flush_far, straddle_flush, free_wall, free_wall_far_out, free_wall_proud, free_wall_sunk, "
                    "shadow_spot, shadow_point, shadow_light_image). "
                    "Empty places none.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Links.Name = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.decals",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Decals laid on the walls of golden_linked_views once it is resident: across_opening, far_room or "
                    "far_out. Empty lays none.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Decals.Name = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.marks",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Marks left on golden_linked_views once it is resident: wall, crowd, or crate with "
                    "render_host.link straddle_head_on. Empty leaves none.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Marks.Name = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.marks.kind",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = Marks.KindPath,
            .CurrentValue = Marks.KindPath,
            .Flags = CVarFlags::Transient,
            .Help = "The decal.mark asset render_host.marks leaves.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Marks.KindPath = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.link.lights",
            .Owner = "render_host",
            .Type = CVarType::Int,
            .DefaultValue = std::int64_t{ 0 },
            .CurrentValue = std::int64_t{ 0 },
            .Flags = CVarFlags::Transient,
            .Help = "Point lights placed in front of the two ends of render_host.link's first link, half at each, for "
                    "timing light through links.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                Links.LightCount = static_cast<int>(std::get<std::int64_t>(ctx.NewValue));
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.link.live_light",
            .Owner = "render_host",
            .Type = CVarType::Bool,
            .DefaultValue = false,
            .CurrentValue = false,
            .Flags = CVarFlags::Transient,
            .Help = "Every link of render_host.link's figure carries live light.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                Links.EveryLinkCarriesLiveLight = std::get<bool>(ctx.NewValue);
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.link.light_range",
            .Owner = "render_host",
            .Type = CVarType::Double,
            .DefaultValue = 6.0,
            .CurrentValue = 6.0,
            .Flags = CVarFlags::Transient,
            .Help = "How far render_host.link.lights reach, metres.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                Links.LightRange = static_cast<float>(std::get<double>(ctx.NewValue));
            },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.still",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Set at start-up: PNG to write of the scene once all of it has arrived and settled; the run exits after it. "
                    "Empty writes none.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) { Still.Path = std::get<std::string>(ctx.NewValue); },
        });

        engine.Console().Registry().RegisterCVar({
            .Name = "render_host.ui.picture",
            .Owner = "render_host",
            .Type = CVarType::String,
            .DefaultValue = std::string{},
            .CurrentValue = std::string{},
            .Flags = CVarFlags::Transient,
            .Help = "Texture the host shows where the UI names host:golden.picture "
                    "(\"asset://textures/dev/checker.png\"). Empty shows none.",
            .Source = { "render_host" },
            .OnChange = [this](const CVarChangeContext& ctx) {
                Picture.Path = std::get<std::string>(ctx.NewValue);
            },
        });
    }

    void OnRegisterPostEffects(PostEffectCatalog& catalog) override
    {
        DisplaceEffect = catalog.Register(PostEffectDesc{
            .Name = "render_host.displace",
            .FragmentSpirv = std::span<const std::uint32_t>(kGoldenDisplaceFragSpv, kGoldenDisplaceFragSpvWordCount),
            .Domain = PostEffectDomain::Scene,
            .Order = 0,
        });
    }

    void OnRegisterMaterialShaders(MaterialShaderCatalog& catalog) override
    {
        (void)catalog.Register(MaterialShaderDesc{
            .Name = "render_host.params_emit",
            .FragmentSpirv = std::span<const std::uint32_t>(kGoldenParamsEmitFragSpv, kGoldenParamsEmitFragSpvWordCount),
        });
    }

    void OnRegisterSystems(SystemRegisterContext& ctx) override
    {
        ctx.Schedule.Register<PostEffectFigureSystem>(GetEngine(), PostFade, PostDisplace, PostBloom, PostCrt,
                                                      PostSubmerged, DisplaceEffect);
        ctx.Schedule.Register<ScriptedCameraPathSystem>(Camera, ScriptedCamera);
        ctx.Schedule.Register<CameraPoseSystem>(Camera, Pose, Origin);
        ctx.Schedule.Register<UiHostSystem>(GetEngine(), UiPackagePath, Picture);
        ctx.Schedule.Register<DebugLineFigureSystem>(DebugLineFigure);
        ctx.Schedule.Register<OutlineFigureSystem>(OutlineFigure);
        ctx.Schedule.Register<ParticleFigureSystem>(GetEngine(), Particles, Still.FramesSinceArrival);
        ctx.Schedule.Register<LinkFigureSystem>(GetEngine(), Camera, Links, Origin);
        ctx.Schedule.Register<DecalFigureSystem>(GetEngine(), Decals);
        ctx.Schedule.Register<MarkFigureSystem>(GetEngine(), Marks, Links.Entities);
        ctx.Schedule.Register<StillShotSystem>(GetEngine(), Still, [this] {
            return (UiPackagePath.empty() || Picture.HasArrived()) && Particles.HasArrived() && Links.HasArrived()
                && Decals.HasArrived() && Marks.HasArrived();
        });
    }

    void OnShutdown(GameShutdownContext&) override
    {
        if (Picture.Image != kInvalidUiHostImage)
            GetEngine().Graphics().MainRenderer.GetUiTextures().WithdrawHostImage(Picture.Image);
        Picture.Texture.Reset();
        Particles.Effect.reset();
        Marks.Kind.reset();
        World& world = GetEngine().World().Entities();
        for (std::vector<EntityId>* placed : { &Links.Entities, &Decals.Entities })
        {
            for (const EntityId entity : *placed)
                if (world.IsAlive(entity))
                    world.DestroyEntity(entity);
            placed->clear();
        }
        RuntimeAssets& assets = GetEngine().Content().Assets();
        if (Links.CubeMesh.IsValid() && assets.StaticMeshes != nullptr)
            assets.StaticMeshes->Release(Links.CubeMesh);
        if (Links.CubeMaterials.IsValid())
            assets.MaterialSets.Release(Links.CubeMaterials);
        Links.CubeMesh = {};
        Links.CubeMaterials = {};
        world.GetResource<ActiveCameraService>().SetActive(EntityId{});
        if (Camera.IsValid() && world.IsAlive(Camera))
            world.DestroyEntity(Camera);
        Camera = EntityId{};
    }

private:
    EntityId Camera;
    bool ScriptedCamera = false;
    CameraPose Pose;
    Vec3d Origin = Vec3d::Zero();
    bool DebugLineFigure = false;
    bool OutlineFigure = false;
    double PostFade = 0.0;
    double PostDisplace = 0.0;
    double PostBloom = 0.0;
    double PostCrt = 0.0;
    double PostSubmerged = 0.0;
    PostEffectId DisplaceEffect;
    std::string UiPackagePath;
    ParticleFigure Particles;
    LinkFigure Links;
    DecalFigure Decals;
    MarkFigure Marks;
    HostPicture Picture;
    StillShot Still;
};

extern "C" SENCHA_GAME_EXPORT Game* SenchaCreateGameModule()
{
    static RenderHostGame instance;
    return &instance;
}

SENCHA_EXPORT_GAME_MODULE_ABI()
