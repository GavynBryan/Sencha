// Ribbons (docs/renderer/particles.md, "Ribbons"): storage order is spawn order
// through expiry and block reuse, the strip reaches its emitter, a jump breaks
// it, and culling, the budget and a lost anchor keep it whole.

#include "ParticleTestContent.h"

#include <math/HalfFloat.h>
#include <math/OctahedralVector.h>
#include <particles/ParticleBounds.h>
#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <numbers>
#include <vector>

namespace
{
constexpr std::uint32_t kEverything = std::numeric_limits<std::uint32_t>::max();
constexpr double kFrame = 1.0 / 60.0;

// A trail drawn as a ribbon: four a metre, lives of `lifetime`.
std::string Ribbon(std::string_view lifetime = "[0.5, 0.5]", std::string_view extra = {})
{
    return std::format(R"({{ "emitters": [ {{ "render": "ribbon", "max_particles": 4096, "per_metre": 4,
        "lifetime": {}, "size": [0.2, 0.2]{} }} ] }})", lifetime, extra);
}

Vec3d PositionOf(const ParticleRenderInstance& instance)
{
    return Vec3d(instance.Position[0], instance.Position[1], instance.Position[2]);
}

bool IsJoint(const ParticleRenderInstance& instance)
{
    return (instance.Appearance >> 28 & 3u) == static_cast<std::uint32_t>(ParticleQuadShape::Ribbon);
}

bool EndsStrip(const ParticleRenderInstance& instance)
{
    return (instance.Appearance & kParticleRibbonEnds) != 0;
}

// The segments particle_billboard.vert.glsl draws from the stream: one from
// each ribbon joint that does not end its strip to the record after it.
std::vector<std::array<Vec3d, 2>> Segments(const ParticleRenderFrame& frame)
{
    std::vector<std::array<Vec3d, 2>> segments;
    for (std::size_t k = 0; k + 1 < frame.Instances.size(); ++k)
        if (IsJoint(frame.Instances[k]) && !EndsStrip(frame.Instances[k]))
            segments.push_back({ PositionOf(frame.Instances[k]), PositionOf(frame.Instances[k + 1]) });
    return segments;
}

// The ribbon's corners at a joint as the shader places them: across the
// camera's view of the joint's direction, half its width each side.
std::array<Vec3d, 2> JointCorners(const ParticleRenderInstance& joint, const ParticleRenderFrame& frame)
{
    const Vec3d at = PositionOf(joint);
    const Vec3d toCamera = (frame.CameraPosition - at).Normalized();
    Vec3d side = UnpackOctahedral(joint.Axis).Cross(toCamera);
    const float seen = side.Magnitude();
    side = seen > 1.0e-4f ? side * (1.0f / seen) : frame.CameraRight;
    return { at - side * joint.HalfSize, at + side * joint.HalfSize };
}

ParticleRenderFrame Extracted(const ParticleTestContent& content, const CameraRenderData& camera,
                              std::uint32_t budget = kEverything)
{
    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    extractor.Extract(content.Runtime, camera, nullptr, budget, frame);
    return frame;
}

const CameraRenderData kAbove = ParticleTestContent::CameraLooking(Vec3d(0.0f, 60.0f, 0.01f), Vec3d::Zero());
} // namespace

// Lives drawn at random expire out of spawn order and free blocks mid-life;
// storage order stays spawn order, so ages fall along it, and the emitter still
// holds ceil(n / B) blocks, all full but the last.
TEST(ParticleRibbon, StorageOrderStaysSpawnOrderThroughExpiryAndBlockReuse)
{
    ParticleTestContent content(ParticleLimits{ .Particles = 4096, .BlockSize = 8 });
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata",
        R"({ "emitters": [ { "render": "ribbon", "max_particles": 2048, "rate": 400, "lifetime": [0.05, 1.5],
             "size": [0.2, 0.2] } ] })");
    const ParticleEffectHandle handle = content.Hold(effect, Vec3d::Zero());
    std::uint32_t expired = 0;
    for (int frame = 0; frame < 240; ++frame)
    {
        content.Follow(handle, Vec3d(static_cast<float>(frame) * 0.05f, 0.0f, 0.0f), kFrame);
        expired += content.Runtime.LastUpdate().Expired;
        const ParticleEffectInstance& instance = *content.Runtime.Find(handle);
        const ParticleEmitterState& state = instance.Emitters[0];
        float previous = std::numeric_limits<float>::max();
        std::uint32_t blocks = 0;
        content.Runtime.ForEachRun(state, [&](std::size_t first, std::uint32_t count) {
            ++blocks;
            for (std::size_t p = first; p < first + count; ++p)
            {
                const float age = content.Runtime.Blocks().Columns().Age[p];
                ASSERT_LE(age, previous) << "frame " << frame << ": stored out of spawn order";
                previous = age;
            }
        });
        EXPECT_EQ(blocks, (state.Count + 7) / 8) << "frame " << frame;
    }
    EXPECT_GT(expired, 1000u) << "most expired, many out of the order they spawned in";
    EXPECT_GT(content.Runtime.LiveParticles(), 300u);
}

// The strip runs through its particles in spawn order to the emitter itself,
// each joint as wide and as coloured as its particle, along its life.
TEST(ParticleRibbon, TheStripRunsThroughItsParticlesToTheEmitter)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata", Ribbon("[2, 2]",
        R"(, "size_over_life": [ { "at": 0, "value": 1 }, { "at": 1, "value": 0 } ],
             "color_over_life": [ { "at": 0, "color": [1, 1, 1] }, { "at": 1, "color": [1, 0, 0] } ])"));
    Vec3d at(-4.0f, 0.0f, 0.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at);
    for (int frame = 0; frame < 30; ++frame)
    {
        at.X += 0.11f;
        content.Follow(handle, at, kFrame);
    }
    const ParticleRenderFrame frame = Extracted(content, kAbove);
    ASSERT_EQ(frame.Instances.size(), content.Runtime.LiveParticles() + 1u) << "a joint a particle, and the head";
    const ParticleRenderInstance& head = frame.Instances.back();
    EXPECT_NEAR((PositionOf(head) - at).Magnitude(), 0.0f, 1.0e-5f) << "it reaches the emitter";
    EXPECT_TRUE(EndsStrip(head));
    EXPECT_NEAR(head.HalfSize, 0.1f, 1.0e-5f) << "as wide as a particle just spawned";
    for (std::size_t k = 0; k + 1 < frame.Instances.size(); ++k)
    {
        const ParticleRenderInstance& joint = frame.Instances[k];
        ASSERT_TRUE(IsJoint(joint));
        EXPECT_FALSE(EndsStrip(joint)) << k;
        EXPECT_LT(PositionOf(joint).X, PositionOf(frame.Instances[k + 1]).X) << "oldest first, toward the head";
        const Vec3d along = UnpackOctahedral(joint.Axis);
        EXPECT_GT(along.X, 0.999f) << "its direction is the strip's there";
        const float life = static_cast<float>(joint.EmissiveShape >> 16) / 65535.0f;
        EXPECT_NEAR(joint.HalfSize, 0.1f * (1.0f - life), 2.0e-3f) << "narrowing over life";
    }
    const std::vector<std::array<Vec3d, 2>> segments = Segments(frame);
    ASSERT_EQ(segments.size(), frame.Instances.size() - 1);
    for (std::size_t n = 0; n + 1 < segments.size(); ++n)
        EXPECT_NEAR((segments[n][1] - segments[n][0]).Magnitude(), 0.25f, 1.0e-3f) << "a joint every quarter metre";
    EXPECT_LT((segments.back()[1] - segments.back()[0]).Magnitude(), 0.25f) << "and the last reaches the emitter";
}

// The demonstration trail on a projectile at 80 m/s: one strip from the oldest
// living particle to the projectile, no longer between joints than its spacing.
TEST(ParticleRibbon, TheRibbonTrailFollowsAProjectileToItsTip)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.AddFixture("ribbon_trail");
    Vec3d at(-40.0f, 1.0f, 0.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at, 5, ParticleSimulationSpace::World,
                                                     ParticleInstanceKind::Placed);
    for (int frame = 0; frame < 45; ++frame)
    {
        at.X += 80.0f * static_cast<float>(kFrame);
        content.Follow(handle, at, kFrame);
    }
    const CameraRenderData side = ParticleTestContent::CameraLooking(Vec3d(-10.0f, 3.0f, 40.0f), Vec3d(-10.0f, 1.0f, 0.0f));
    const ParticleRenderFrame frame = Extracted(content, side);
    std::vector<const ParticleRenderInstance*> joints;
    for (const ParticleRenderInstance& instance : frame.Instances)
        if (IsJoint(instance))
            joints.push_back(&instance);
    ASSERT_GT(joints.size(), 50u);
    EXPECT_NEAR((PositionOf(*joints.back()) - at).Magnitude(), 0.0f, 1.0e-4f) << "it reaches the projectile";
    for (std::size_t k = 0; k + 1 < joints.size(); ++k)
    {
        EXPECT_FALSE(EndsStrip(*joints[k])) << "one unbroken strip";
        EXPECT_LE((PositionOf(*joints[k + 1]) - PositionOf(*joints[k])).Magnitude(), 0.25f + 1.0e-3f);
    }
    EXPECT_GT(at.X - PositionOf(*joints.front()).X, 20.0f) << "0.3 s of flight at 80 m/s";
}

// Neighbouring segments share a joint's corners, so the strip has no cracks.
TEST(ParticleRibbon, NeighbouringSegmentsShareTheirJointsCorners)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata", Ribbon("[3, 3]"));
    const ParticleEffectHandle handle = content.Hold(effect, Vec3d::Zero());
    for (int frame = 0; frame < 90; ++frame)
    {
        const float angle = static_cast<float>(frame) * 0.06f;
        content.Follow(handle, Vec3d(std::cos(angle) * 3.0f, std::sin(angle * 2.0f), std::sin(angle) * 3.0f), kFrame);
    }
    const CameraRenderData camera = ParticleTestContent::CameraLooking(Vec3d(2.0f, 8.0f, 9.0f), Vec3d::Zero());
    const ParticleRenderFrame frame = Extracted(content, camera);
    ASSERT_GT(frame.Instances.size(), 20u);
    for (std::size_t k = 1; k + 1 < frame.Instances.size(); ++k)
    {
        // The segment ending here and the one starting here place this joint's
        // corners from the same record, so they meet exactly.
        const std::array<Vec3d, 2> corners = JointCorners(frame.Instances[k], frame);
        EXPECT_NEAR((corners[1] - corners[0]).Magnitude(), 2.0f * frame.Instances[k].HalfSize, 1.0e-4f);
    }
}

// A teleport breaks the strip: no segment joins a particle spawned before the
// jump to one after it, nor to the head while nothing has spawned since.
TEST(ParticleRibbon, ATeleportBreaksTheStripRatherThanDrawingAcrossTheJump)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata", Ribbon("[5, 5]"));
    Vec3d at(-20.0f, 0.0f, 0.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at);
    for (int frame = 0; frame < 20; ++frame)
    {
        at.X += 0.5f;
        content.Follow(handle, at, kFrame);
    }
    at = Vec3d(10.0f, 0.0f, 0.0f);
    content.Follow(handle, at, kFrame, 1);
    const auto crossesTheJump = [](const std::array<Vec3d, 2>& segment) {
        return (segment[0].X < 0.0f) != (segment[1].X < 0.0f);
    };
    ParticleRenderFrame frame = Extracted(content, kAbove);
    EXPECT_TRUE(std::ranges::none_of(Segments(frame), crossesTheJump)) << "the head stands alone after the jump";
    for (int step = 0; step < 10; ++step)
    {
        at.X += 0.5f;
        content.Follow(handle, at, kFrame, 1);
        frame = Extracted(content, kAbove);
        EXPECT_TRUE(std::ranges::none_of(Segments(frame), crossesTheJump)) << "frame " << step;
    }
    const auto after = std::ranges::count_if(Segments(frame), [](const auto& segment) { return segment[0].X > 0.0f; });
    EXPECT_EQ(after, 20) << "and the strip after it runs to the head";
}

// The particle that started the strip after a jump may expire before older
// ones: its break passes to the particle after it, and to the next one spawned
// if it was the newest.
TEST(ParticleRibbon, ABreakSurvivesTheParticleThatCarriedItExpiring)
{
    ParticleTestContent content;
    // Spawned before the jump they live long; after it, the first few die young.
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata", Ribbon("[0.05, 4]"));
    Vec3d at(-20.0f, 0.0f, 0.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at);
    for (int frame = 0; frame < 30; ++frame)
    {
        at.X += 0.5f;
        content.Follow(handle, at, kFrame);
    }
    at = Vec3d(10.0f, 0.0f, 0.0f);
    content.Follow(handle, at, kFrame, 1);
    const auto crossesTheJump = [](const std::array<Vec3d, 2>& segment) {
        return (segment[0].X < 0.0f) != (segment[1].X < 0.0f);
    };
    std::uint32_t expired = 0;
    for (int frame = 0; frame < 120; ++frame)
    {
        at.X += 0.25f;
        content.Follow(handle, at, kFrame, 1);
        expired += content.Runtime.LastUpdate().Expired;
        EXPECT_TRUE(std::ranges::none_of(Segments(Extracted(content, kAbove)), crossesTheJump)) << "frame " << frame;
    }
    EXPECT_GT(expired, 50u);
}

// Culled by where its particles and its head are: a camera that sees only the
// emitter, the newest particle far behind it, still draws the strip's end.
TEST(ParticleRibbon, CullingCountsTheHead)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata",
        R"({ "emitters": [ { "render": "ribbon", "max_particles": 64, "per_metre": 0.1, "lifetime": [10, 10],
             "size": [0.2, 0.2] } ] })");
    Vec3d at(0.0f, 0.0f, 0.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at);
    for (int frame = 0; frame < 20; ++frame)
    {
        at.X += 0.95f;
        content.Follow(handle, at, kFrame);
    }
    ASSERT_EQ(content.Runtime.LiveParticles(), 1u) << "one particle, ten metres back";
    const CameraRenderData near = ParticleTestContent::CameraLooking(at + Vec3d(1.0f, 0.0f, 3.0f), at);
    const ParticleRenderFrame frame = Extracted(content, near);
    EXPECT_EQ(frame.EmittersCulled, 0u);
    EXPECT_EQ(Segments(frame).size(), 1u) << "the segment to the head is drawn";
}

// A trail that crosses into another zone, whose source then unloads: the strip
// keeps every particle, loses its head, and is culled where it lies.
TEST(ParticleRibbon, ATrailWhoseAnchorIsLostKeepsItsStripWithoutAHead)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata", Ribbon("[4, 4]"));
    Vec3d at(-50.0f, 0.0f, 0.0f);
    const ParticleEffectHandle handle =
        content.Hold(effect, at, 7, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    for (int frame = 0; frame < 60; ++frame)
    {
        at.X += 1.5f;
        content.Follow(handle, at, kFrame);
    }
    const std::uint32_t live = content.Runtime.LiveParticles();
    content.Runtime.End(handle, ParticleEndPolicy::Expire);
    content.Hide(kFrame);
    ParticleRenderFrame frame = Extracted(content, kAbove);
    EXPECT_EQ(frame.Instances.size(), content.Runtime.LiveParticles()) << "no head once it follows nothing";
    EXPECT_EQ(content.Runtime.LiveParticles(), live);
    EXPECT_TRUE(EndsStrip(frame.Instances.back()));

    const CameraRenderData farEnd = ParticleTestContent::CameraLooking(Vec3d(-45.0f, 2.0f, 4.0f), Vec3d(-45.0f, 0.0f, 0.0f));
    frame = Extracted(content, farEnd);
    EXPECT_EQ(frame.EmittersCulled, 0u) << "culled by its particles, not by the anchor it lost";
}

// Over the budget the boundary ribbon keeps its newest joints, head included,
// as one unbroken strip; what is left out is the oldest.
TEST(ParticleRibbon, OverTheBudgetARibbonKeepsItsNewestJoints)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata", Ribbon("[4, 4]"));
    Vec3d at(-10.0f, 0.0f, 0.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at);
    for (int frame = 0; frame < 40; ++frame)
    {
        at.X += 0.5f;
        content.Follow(handle, at, kFrame);
    }
    const ParticleRenderFrame all = Extracted(content, kAbove);
    const ParticleRenderFrame some = Extracted(content, kAbove, 10);
    ASSERT_EQ(some.Instances.size(), 10u);
    EXPECT_EQ(some.ParticlesOverBudget, all.Instances.size() - 10u);
    for (std::size_t k = 0; k < 10; ++k)
        EXPECT_EQ(PositionOf(some.Instances[k]), PositionOf(all.Instances[all.Instances.size() - 10 + k]));
    EXPECT_EQ(Segments(some).size(), 9u);
}

// A local-space ribbon is carried with its frame and its head is the frame's origin.
TEST(ParticleRibbon, ALocalRibbonIsDrawnThroughItsFrame)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://fx/ribbon.sdata",
        R"({ "emitters": [ { "render": "ribbon", "max_particles": 64, "rate": 20, "lifetime": [2, 2],
             "shape": "cone", "angle": 0, "speed": [1, 1], "size": [0.1, 0.1] } ] })");
    const Vec3d at(3.0f, 0.0f, 0.0f);
    const Quatf turned = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), -std::numbers::pi_v<float> / 2.0f);
    const ParticleEffectHandle handle = content.Hold(effect, at, 1, ParticleSimulationSpace::Local);
    for (int frame = 0; frame < 30; ++frame)
        content.Follow(handle, at, kFrame, 0, turned);
    const ParticleRenderFrame frame = Extracted(content, kAbove);
    ASSERT_GT(frame.Instances.size(), 5u);
    EXPECT_NEAR((PositionOf(frame.Instances.back()) - at).Magnitude(), 0.0f, 1.0e-5f);
    // Up in its frame is +x in the world: the strip runs back along +x toward the head.
    for (std::size_t k = 0; k + 1 < frame.Instances.size(); ++k)
        EXPECT_GE(PositionOf(frame.Instances[k]).X, PositionOf(frame.Instances[k + 1]).X);
    EXPECT_GT(PositionOf(frame.Instances.front()).X, at.X + 0.4f) << "half a second at a metre a second";
}

TEST(ParticleRibbon, TheCompilerRefusesWhatARibbonCannotDraw)
{
    const struct
    {
        const char* Extra;
        const char* Field;
    } refused[] = {
        { R"(, "bursts": [ { "count": 4 } ])", "bursts" },
        { R"(, "rate": 10)", "per_metre" },
        { R"(, "rotation": [0, 90])", "rotation" },
        { R"(, "spin": [0, 90])", "spin" },
        { R"(, "sort": true)", "sort" },
        { R"(, "facing": "velocity")", "facing" },
        { R"(, "flipbook": { "columns": 2, "rows": 2 })", "flipbook" },
        { R"(, "mesh": "asset://meshes/dev/cube.smesh")", "mesh" },
        { R"(, "orient": "velocity")", "orient" },
    };
    for (const auto& test : refused)
    {
        const std::optional<JsonValue> data = JsonParse(Ribbon("[1, 1]", test.Extra));
        ASSERT_TRUE(data.has_value());
        ParticleEffect effect;
        std::vector<AssetRef> dependencies;
        std::string error;
        EXPECT_FALSE(CompileParticleEffect(*data, effect, dependencies, error)) << test.Extra;
        EXPECT_NE(error.find(test.Field), std::string::npos) << error;
    }
    const std::shared_ptr<ParticleEffect> ribbon = ParticleTestContent::Compile(Ribbon("[1, 1]",
        R"(, "size_over_life": [ { "at": 0, "value": 1 }, { "at": 0.5, "value": 3 } ])"));
    EXPECT_FLOAT_EQ(ribbon->Emitters[0].MaxReach, 0.3f) << "half its widest width";
}
