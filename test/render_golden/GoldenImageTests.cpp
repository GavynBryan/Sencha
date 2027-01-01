// Does the renderer still produce the same picture?
//
// Everything else in this suite runs without a device, which is right for
// policy and blind to the one thing a renderer exists to produce. A whole class
// of defect leaves every counter correct and every assertion green and shows up
// only in the image: a material setting parsed, validated, round-tripped, and
// never reaching a shader; two paths that should agree drifting apart; a pass
// drawing the right geometry through the wrong state. Those were found by a
// person looking at captures, which means they were found at whatever rate
// someone happened to look.
//
// This is the detector. It renders a scene the same way twice -- once now, once
// when the reference was recorded -- and compares. The comparison can be exact
// because the renderer is bit-deterministic frame to frame on one build:
// measured, not assumed, three runs of this scene produced byte-identical
// files.
//
// When it fails, one of two things is true, and only a person can say which:
// something broke, or the change was meant to alter the image. For the second,
// look at the .actual.png written beside the reference, then replace the
// reference with it in the same commit as the change that moved it.
//
// It skips rather than fails without a GPU or a display, so a machine that
// cannot run it says so instead of blocking.

#include <gtest/gtest.h>

#include <DeviceTestSupport.h>

#include <assets/texture/Image.h>
#include <core/json/JsonParser.h>
#include <assets/texture/ImageLoader.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <optional>

namespace
{

// The host exits by itself after its picture; this ends a run whose scene never arrives.
constexpr int kGiveUpSeconds = 120;

struct GoldenScene
{
    const char* Name;
    const char* Map;
    // Cook through the editor rather than the assetless level cook. A level
    // that places assets by handle needs the asset-full cook: handles cannot
    // reproduce their paths without their stores, and the editor is the
    // process composed with all of them.
    bool EditorCook = false;

    // Extra startup cvars, appended verbatim. A scene that needs the host to
    // do something beyond loading a map says so here rather than growing a
    // boolean per capability.
    const char* ExtraArgs = "";

    // Environment assignments for the run, for budgets a scene exercises.
    const char* Environment = "";
};

[[nodiscard]] std::filesystem::path ReferenceDir()
{
    return std::filesystem::path(SENCHA_GOLDEN_REFERENCE_DIR);
}

// The runtime loads only cooked scenes, and .cooked/ is gitignored -- nothing
// populates it, so a test that assumes it exists passes only on machines with
// local leftovers. Cook the fixture on every run instead: it costs well under
// a second per scene, and it puts the cook inside the net, which is where it
// belongs -- a cook change that moves the image should fail this test.
// Fixtures the scenes place (the skinned rig) regenerate before every run, so
// the artifacts always match the current format version instead of rotting as
// committed bytes.
[[nodiscard]] bool GenerateFixtures()
{
    const std::string command =
        std::string("SENCHA_SKINNED_FIXTURE_ROOT=") + SENCHA_GOLDEN_CONTENT_ROOT + "/assets "
        + SENCHA_GOLDEN_COOK + " --gtest_filter=SkinnedFixture.Generate >/dev/null 2>&1";
    std::system(command.c_str());
    return std::filesystem::exists(std::filesystem::path(SENCHA_GOLDEN_CONTENT_ROOT)
                                   / "assets" / "meshes" / "dev" / "golden_rig.skmesh");
}

// Source assets the scenes reference but the level cook does not touch: the
// authored UI documents above all. The assetless cook deliberately cooks a
// level and nothing else, so anything living beside it has to be imported
// separately or it never reaches the runtime.
[[nodiscard]] bool ImportContent()
{
    const std::string command =
        std::string("SENCHA_CONTENT_IMPORT_ROOT=") + SENCHA_GOLDEN_CONTENT_ROOT + "/assets "
        + SENCHA_GOLDEN_COOK + " --gtest_filter=ContentImport.Generate >/dev/null 2>&1";
    std::system(command.c_str());
    return std::filesystem::exists(std::filesystem::path(SENCHA_GOLDEN_CONTENT_ROOT)
                                   / "assets" / ".cooked" / "ui" / "golden.rml.sui");
}

// Kyusu's log files go under the user data folder, so its runs here get one of their own.
[[nodiscard]] std::string EditorCommand()
{
    return "XDG_DATA_HOME=" + (std::filesystem::temp_directory_path() / "sencha-golden").string()
        + " SENCHA_PRESENT_MODE=IMMEDIATE " + SENCHA_GOLDEN_EDITOR;
}

[[nodiscard]] bool CookScene(const GoldenScene& scene)
{
    const std::string authored = std::string(SENCHA_GOLDEN_CONTENT_ROOT) + "/assets/"
        + scene.Map + ".sscene";
    const std::string command = scene.EditorCook
        ? EditorCommand()
            + " --project " + SENCHA_GOLDEN_CONTENT_ROOT + "/project.senchaproj"
            + " +editor.open " + authored
            + " +cook --rebuild full +set app.exit_after_frames 3000 >/dev/null 2>&1"
        : std::string("SENCHA_COOK_LEVEL=") + authored
            + " SENCHA_COOK_ROOT=" + SENCHA_GOLDEN_CONTENT_ROOT + "/assets "
            + SENCHA_GOLDEN_COOK + " --gtest_filter=CookLevel.Generate >/dev/null 2>&1";
    std::system(command.c_str());

    const std::filesystem::path cooked = std::filesystem::path(SENCHA_GOLDEN_CONTENT_ROOT)
        / "assets" / ".cooked" / (std::string(scene.Map) + ".smap");
    return std::filesystem::exists(cooked);
}

// Runs the render host on `scene` until it has written `output` and exited; its exit status.
[[nodiscard]] int RunRenderHost(const GoldenScene& scene, const std::filesystem::path& output)
{
    std::error_code ignored;
    std::filesystem::remove(output, ignored);

    // IMMEDIATE so the run is not paced by the display's refresh rate; the picture's
    // frame is counted from the scene's arrival, so timing does not affect what it is.
    const std::string command =
        std::string("SENCHA_PRESENT_MODE=IMMEDIATE ") + scene.Environment + " timeout -k 10 " + std::to_string(kGiveUpSeconds)
        + " " + SENCHA_GOLDEN_APP + " --game " + SENCHA_GOLDEN_MODULE
        + " --content-root " + SENCHA_GOLDEN_CONTENT_ROOT + "/assets"
        // A reference image is of the scene, not of whatever window mode or
        // frame cap the developer running the suite last saved.
        + " --settings none --logs none"
        + " +map " + scene.Map
        + " +set render_host.still " + output.string()
        + " " + scene.ExtraArgs
        + " >/dev/null 2>&1";
    return std::system(command.c_str());
}

// Renders `scene` and writes the capture to `output`. False when the run crashed, on
// the way out included, or left no file: a failed render rather than a changed image.
[[nodiscard]] bool RenderScene(const GoldenScene& scene, const std::filesystem::path& output)
{
    return RunRenderHost(scene, output) == 0 && std::filesystem::exists(output);
}

struct Comparison
{
    bool SameSize = false;
    std::size_t DifferingPixels = 0;
    std::size_t TotalPixels = 0;
    // Differing channels by how many 8-bit levels they moved: 1, 2, 3-4, 5-8,
    // 9-16, 17 or more. For the person deciding whether a change is a rounding
    // shift or a real one; it never affects the verdict, which stays exact.
    std::array<std::size_t, 6> LevelHistogram{};
    int LargestLevelDifference = 0;
    // Mean signed difference per channel, actual minus reference.
    std::array<double, 3> MeanSignedDifference{};
};

// `firstRow` skips the rows above it, for a capture whose top shows a machine's paths.
[[nodiscard]] Comparison Compare(const Image& reference, const Image& actual, std::size_t firstRow = 0)
{
    Comparison result;
    result.SameSize = reference.Width == actual.Width && reference.Height == actual.Height;
    if (!result.SameSize)
        return result;

    result.TotalPixels = static_cast<std::size_t>(reference.Width) * reference.Height;
    std::array<std::int64_t, 3> signedTotal{};
    for (std::size_t pixel = firstRow * reference.Width; pixel < result.TotalPixels; ++pixel)
    {
        const std::size_t byte = pixel * 4;
        // Alpha is forced opaque on capture, so three channels is the whole
        // comparison.
        bool differs = false;
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            const int difference = static_cast<int>(actual.Pixels[byte + channel])
                                 - static_cast<int>(reference.Pixels[byte + channel]);
            if (difference == 0)
                continue;
            differs = true;
            signedTotal[channel] += difference;
            const int magnitude = std::abs(difference);
            result.LargestLevelDifference = std::max(result.LargestLevelDifference, magnitude);
            const std::size_t bucket = magnitude == 1 ? 0 : magnitude == 2 ? 1 : magnitude <= 4 ? 2
                                     : magnitude <= 8 ? 3 : magnitude <= 16 ? 4 : 5;
            ++result.LevelHistogram[bucket];
        }
        if (differs)
            ++result.DifferingPixels;
    }
    for (std::size_t channel = 0; channel < 3; ++channel)
        result.MeanSignedDifference[channel] =
            static_cast<double>(signedTotal[channel]) / static_cast<double>(result.TotalPixels);
    return result;
}

void CheckScene(const GoldenScene& scene)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";

    const std::filesystem::path reference = ReferenceDir() / (std::string(scene.Name) + ".png");
    const std::filesystem::path actual =
        ReferenceDir() / (std::string(scene.Name) + ".actual.png");

    ASSERT_TRUE(GenerateFixtures())
        << "the skinned fixture did not generate, so the scenes cannot reference it";
    ASSERT_TRUE(ImportContent())
        << "the content root's source assets did not import, so a scene that "
           "references one would render without it and quietly differ";
    ASSERT_TRUE(CookScene(scene))
        << "the level did not cook, so nothing below this describes the renderer";
    ASSERT_TRUE(RenderScene(scene, actual))
        << "the run crashed or left no capture, so the renderer failed rather than changed";

    const std::optional<Image> actualImage = LoadImageFromFile(actual.string());
    ASSERT_TRUE(actualImage.has_value()) << "could not decode the capture at " << actual;

    if (!std::filesystem::exists(reference))
    {
        FAIL() << "no reference image for '" << scene.Name << "'. The capture is at "
               << actual << "; if it looks right, commit it as " << reference;
    }

    const std::optional<Image> referenceImage = LoadImageFromFile(reference.string());
    ASSERT_TRUE(referenceImage.has_value()) << "could not decode the reference at " << reference;

    const Comparison comparison = Compare(*referenceImage, *actualImage);
    ASSERT_TRUE(comparison.SameSize)
        << "reference is " << referenceImage->Width << "x" << referenceImage->Height
        << " and the capture is " << actualImage->Width << "x" << actualImage->Height;

    EXPECT_EQ(comparison.DifferingPixels, 0u)
        << comparison.DifferingPixels << " of " << comparison.TotalPixels << " pixels differ ("
        << (100.0 * static_cast<double>(comparison.DifferingPixels)
            / static_cast<double>(comparison.TotalPixels))
        << "%), by at most " << comparison.LargestLevelDifference << " levels. Channels moved by "
        << "1: " << comparison.LevelHistogram[0] << ", 2: " << comparison.LevelHistogram[1]
        << ", 3-4: " << comparison.LevelHistogram[2] << ", 5-8: " << comparison.LevelHistogram[3]
        << ", 9-16: " << comparison.LevelHistogram[4] << ", 17+: " << comparison.LevelHistogram[5]
        << ". Mean signed difference RGB: " << comparison.MeanSignedDifference[0] << ", "
        << comparison.MeanSignedDifference[1] << ", " << comparison.MeanSignedDifference[2]
        << ". Compare " << actual << " against " << reference << ". If the change was "
        << "meant to alter the image, replace the reference with the capture in the same "
        << "commit; otherwise something moved that should not have.";

    if (comparison.DifferingPixels == 0)
    {
        std::error_code ignored;
        std::filesystem::remove(actual, ignored);
    }
}

// What the output pass should write for a surface emitting `emitted` linear light,
// worked out here rather than taken from a capture, so it cannot agree with a
// transform applied twice or not at all.
[[nodiscard]] int ExpectedDisplayLevel(float emitted, float exposure)
{
    constexpr float kKnee = 0.8f;
    float display = emitted * exposure;
    if (display > kKnee)
    {
        const float s = (display - kKnee) / (1.0f - kKnee);
        display = kKnee + (1.0f - kKnee) * s / (1.0f + s);
    }
    const float encoded = display <= 0.0031308f ? display * 12.92f
                                                : 1.055f * std::pow(display, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(std::lround(encoded * 255.0f));
}

// Below 1, `coverage` blends the surface over a black sky.
void CheckEmittedLevel(float emitted, float exposure, float coverage = 1.0f, std::string_view shaderKeys = {},
                       std::optional<float> shown = std::nullopt)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";

    const bool blended = coverage < 1.0f;
    const std::filesystem::path material = std::filesystem::path(SENCHA_GOLDEN_CONTENT_ROOT) / "assets" / "materials"
        / "dev" / "generated_tonemap_ramp.smat";
    std::ofstream(material, std::ios::trunc)
        << "{ \"id\": \"7a3f10c2b95e4d18\", \"version\": 2, \"shading\": \"unlit\", "
        << (blended ? "\"alpha_mode\": \"blend\", " : "") << shaderKeys
        << "\"base_color_factor\": [0, 0, 0, " << coverage << "], \"emissive_factor\": [1, 1, 1], "
        << "\"emissive_strength\": " << emitted << " }\n";

    std::string args = "+set render.exposure " + std::to_string(exposure);
    if (blended)
        for (const char* channel : { "sky_r", "sky_g", "sky_b", "ground_r", "ground_g", "ground_b" })
            args += std::string(" +set render.ambient.") + channel + " 0";
    const GoldenScene scene{ .Name = "tonemap_ramp", .Map = "levels/golden_tonemap_ramp", .ExtraArgs = args.c_str() };
    ASSERT_TRUE(CookScene(scene));
    const std::filesystem::path capture = std::filesystem::temp_directory_path() / "sencha_tonemap_ramp.png";
    ASSERT_TRUE(RenderScene(scene, capture));
    const std::optional<Image> image = LoadImageFromFile(capture.string());
    ASSERT_TRUE(image.has_value());

    const std::size_t pixel = (static_cast<std::size_t>(image->Height / 2) * image->Width + image->Width / 2) * 4;
    const int expected = ExpectedDisplayLevel(shown.value_or(emitted), exposure);
    for (std::size_t channel = 0; channel < 3; ++channel)
        EXPECT_NEAR(static_cast<int>(image->Pixels[pixel + channel]), expected, 1)
            << "a surface emitting " << emitted << " at exposure " << exposure << ", channel " << channel;
}

} // namespace

// Two overlapping styles with the higher priority winning their shared edge, a mesh
// partly behind an unoutlined wall, and an alpha-masked mesh outlined along its cutout.
TEST(GoldenImage, OutlinesFollowPriorityOcclusionAndCutouts)
{
    CheckScene({ .Name = "outlines", .Map = "levels/golden_outline", .EditorCook = true,
                 .ExtraArgs = "+set render_host.outline 1" });
}

// A display effect covers outlines like the rest of the frame: a half fade dims
// them, where drawn after the chain they would stay at full strength.
TEST(GoldenImage, AFadeCoversOutlinesToo)
{
    CheckScene({ .Name = "outline_fade", .Map = "levels/golden_outline", .EditorCook = true,
                 .ExtraArgs = "+set render_host.outline 1 +set render_host.post.fade 0.5" });
}

// The scissor around the highlights clamps at every edge of the view.
TEST(GoldenImage, AnOutlineIsClippedByTheViewNotByItsScissor)
{
    CheckScene({ .Name = "outline_edges", .Map = "levels/golden_outline_edges", .EditorCook = true,
                 .ExtraArgs = "+set render_host.outline 1" });
}

// A mesh reaching past the camera has no meaningful screen bounds, so it takes the view.
TEST(GoldenImage, AnOutlineOnAMeshBehindTheCameraIsNotLost)
{
    CheckScene({ .Name = "outline_behind", .Map = "levels/golden_outline_behind", .EditorCook = true,
                 .ExtraArgs = "+set render_host.outline 1" });
}

// The posed rig, because a skinned mesh binds its posed buffer in the mask too.
TEST(GoldenImage, AnOutlineFollowsTheSkinnedPose)
{
    CheckScene({ .Name = "outline_skinned", .Map = "levels/golden_skinned_pose", .EditorCook = true,
                 .ExtraArgs = "+set render_host.outline 1" });
}

// An effect at weight 0 is not scheduled, so the frame is the plain scene's byte
// for byte; the other two show the chain running before and after the transform.
TEST(GoldenImage, AnEffectAtWeightZeroIsNotScheduled)
{
    CheckScene({ .Name = "shadow_probe", .Map = "levels/shadow_probe", .ExtraArgs = "+set render_host.post.fade 0" });
}

TEST(GoldenImage, ADisplayEffectRunsAfterTheTransform)
{
    CheckScene({ .Name = "post_fade", .Map = "levels/shadow_probe", .ExtraArgs = "+set render_host.post.fade 0.5" });
}

TEST(GoldenImage, BloomSpreadsTheLightAboveItsThreshold)
{
    CheckScene({ .Name = "post_bloom", .Map = "levels/shadow_probe", .ExtraArgs = "+set render_host.post.bloom 1" });
}

TEST(GoldenImage, ASceneEffectRunsBeforeTheTransform)
{
    CheckScene({ .Name = "post_displace", .Map = "levels/shadow_probe", .ExtraArgs = "+set render_host.post.displace 1" });
}

// What is near keeps its light and what is far takes the fluid's colour, from the scene's own depth.
TEST(GoldenImage, ASubmergedViewFadesWithDistance)
{
    CheckScene({ .Name = "post_submerged", .Map = "levels/shadow_probe", .ExtraArgs = "+set render_host.post.submerged 1" });
}

// Still water: its depths darken, it whitens round the post, and the lights glint along it.
TEST(GoldenImage, AFluidSurfaceShowsItsDepthFromAbove)
{
    CheckScene({ .Name = "fluid_surface_above", .Map = "levels/golden_fluid",
                 .ExtraArgs = "+set render_host.camera.pose -2,2.2,3,0,-20" });
}

// The same from below: the room through the window overhead, and the mirrored depths around it.
TEST(GoldenImage, AFluidSurfaceMirrorsItsDepthsFromBelow)
{
    CheckScene({ .Name = "fluid_surface_below", .Map = "levels/golden_fluid",
                 .ExtraArgs = "+set render_host.camera.pose -1.5,-3,-10.3,-25,30" });
}

// Every surface shows what the room's picture holds of it. The signs are off centre, so a face that is mirrored,
// turned or in another's place puts one elsewhere; between them the two views see all six faces.
TEST(GoldenImage, APictureOfARoomLinesUpWithTheRoom)
{
    CheckScene({ .Name = "reflection_picture_up", .Map = "levels/golden_reflections",
                 .ExtraArgs = "+set render.debug.view reflections +set render_host.camera.pose -3.5,-1.2,-3,-135,20" });
    CheckScene({ .Name = "reflection_picture_down", .Map = "levels/golden_reflections",
                 .ExtraArgs = "+set render.debug.view reflections +set render_host.camera.pose 3.5,1.2,3,45,-20" });
}

// The same room, sharp at one end and blurred for the roughest surface at the other, with every level between.
TEST(GoldenImage, APictureOfARoomBlursWithRoughness)
{
    CheckScene({ .Name = "reflection_blur", .Map = "levels/golden_reflections",
                 .ExtraArgs = "+set render.debug.view reflection_blur +set render_host.camera.pose 0,0,3.5,0,0" });
}

// By the picture of the room alone: a mirror shows the far wall with its sign, a block of brushed metal the same
// blurred, a dark floor the more the flatter it is looked along. Paced, so that the picture has faded in by then.
TEST(GoldenImage, SurfacesReflectTheRoomTheyAreIn)
{
    CheckScene({ .Name = "reflecting_metal", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render.reflections.polished_on_screen 0 "
                              "+set render_host.camera.pose -2.6,0.2,1.2,-10,-12" });
    CheckScene({ .Name = "reflecting_floor_and_water", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render.reflections.polished_on_screen 0 "
                              "+set render_host.camera.pose 0.4,-0.6,3.6,0,-10" });
}

// The same two views, with every block standing on its own reflection in the polished floor; the brushed block as before.
TEST(GoldenImage, APolishedSurfaceMirrorsWhatIsOnScreen)
{
    CheckScene({ .Name = "polished_metal_on_screen", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render_host.camera.pose -2.6,0.2,1.2,-10,-12" });
    CheckScene({ .Name = "polished_floor_on_screen", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render_host.camera.pose 0.4,-0.6,3.6,0,-10" });
}

// The sign stands over the reflections in the floor, wherever it is painted.
TEST(GoldenImage, ADecalCoversWhatAPolishedFloorMirrors)
{
    CheckScene({ .Name = "decal_on_polished_floor", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render_host.decals polished_floor "
                              "+set render_host.camera.pose 0.4,-0.6,3.6,0,-10" });
}

// Still water shows a post, a block and the ledge right under themselves, where the room's picture alone would put them
// aside, and a yellow block that no picture holds.
TEST(GoldenImage, AFluidMirrorsWhatIsOnScreen)
{
    CheckScene({ .Name = "reflecting_what_is_on_screen", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render_host.camera.pose 4.7,-1.7,0.6,80,-8 "
                              "+set render_host.particles asset://effects/golden_block.sdata "
                              "+set render_host.particles.point [2.2,-1.5,0.1]" });
}

// From inside a smooth box, whose dark sides show little of the room straight on, as they do from outside.
TEST(GoldenImage, ASurfaceReflectsAsMuchFromBehind)
{
    CheckScene({ .Name = "reflecting_from_behind", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render_host.camera.pose -4.3,-1.2,3.2,-20,0" });
}

// Two openings that face each other, each view down them reflecting its room, in the light carried through.
TEST(GoldenImage, ARoomSeenThroughALinkReflects)
{
    CheckScene({ .Name = "reflecting_through_a_link", .Map = "levels/golden_reflecting_surfaces",
                 .ExtraArgs = "+set r.target_fps 60 +set render_host.origin -0.6,-2,-7.6 "
                              "+set render_host.camera.pose 1,2.2,10.2,0,-14 +set render_host.link corridor "
                              "+set render_host.link.lights 4 +set render_host.link.live_light 1" });
}

// The scanlines and the bent edges cross the authored UI as they cross the scene.
TEST(GoldenImage, AScreenEffectRunsOverTheApplicationUi)
{
    CheckScene({ .Name = "post_crt", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.post.crt 1 +set render_host.ui asset://ui/golden.rml" });
}

// Kyusu's own path: the placed mesh the selection names gets the outline and its
// neighbour does not, through the same mask family and composite as the runtime. Below
// the title bar and breadcrumb, which show this checkout's path.
namespace
{
constexpr std::size_t kBelowPathRows = 80;
// The search field's caret blinks by the clock.
constexpr std::size_t kBelowShelfSearchRows = 460;

struct EditorCapture
{
    std::string Name;
    std::string Level;
    std::string Commands = {};
    std::filesystem::path Project = SENCHA_GOLDEN_CONTENT_ROOT;
    // The rows above this one are not compared.
    std::size_t FirstRow = kBelowPathRows;
};

// Kyusu on a fixture level.
void CheckEditorCapture(const EditorCapture& capture)
{
    const std::filesystem::path reference = ReferenceDir() / (capture.Name + ".png");
    const std::filesystem::path actual = ReferenceDir() / (capture.Name + ".actual.png");
    std::error_code ignored;
    std::filesystem::remove(actual, ignored);
    const std::string root = capture.Project.string();
    const std::string command = EditorCommand()
        + " --settings none --project " + root + "/project.senchaproj"
        // The window is real, so without this a pointer or wheel at the desk reaches it.
        + " +input.exclusive"
        + " +editor.open " + root + "/assets/levels/" + capture.Level + " " + capture.Commands
        + " +render.screenshot " + actual.string() + " 400"
        + " +set app.exit_after_frames 500 >/dev/null 2>&1";
    std::system(command.c_str());

    const std::optional<Image> actualImage = LoadImageFromFile(actual.string());
    const std::optional<Image> referenceImage = LoadImageFromFile(reference.string());
    ASSERT_TRUE(actualImage.has_value()) << "the editor produced no capture";
    ASSERT_TRUE(referenceImage.has_value());
    const Comparison comparison = Compare(*referenceImage, *actualImage, capture.FirstRow);
    ASSERT_TRUE(comparison.SameSize);
    EXPECT_EQ(comparison.DifferingPixels, 0u)
        << comparison.DifferingPixels << " pixels differ, by at most " << comparison.LargestLevelDifference
        << " levels. Compare " << actual << " against " << reference;
    if (comparison.DifferingPixels == 0)
        std::filesystem::remove(actual, ignored);
}

// A project of these fixtures alone, so the shelf lists them alone: what it shows does not change as
// other fixtures come and go.
[[nodiscard]] std::filesystem::path MakeProjectOf(std::initializer_list<const char*> assets)
{
    const std::filesystem::path fixtures = SENCHA_GOLDEN_CONTENT_ROOT;
    const std::filesystem::path folder = std::filesystem::path(SENCHA_GOLDEN_MODULE).parent_path() / "golden_project";
    std::filesystem::remove_all(folder);
    for (const char* asset : assets)
    {
        const std::filesystem::path copy = folder / "assets" / asset;
        std::filesystem::create_directories(copy.parent_path());
        std::filesystem::copy_file(fixtures / "assets" / asset, copy);
    }
    std::ofstream(folder / "project.senchaproj") << R"({ "name": "Golden", "gameModule": "../game.so", "contentRoots": ["assets"] })";
    return folder;
}
} // namespace

TEST(GoldenImage, ASelectedPlacedMeshIsOutlinedInAViewport)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";
    CheckEditorCapture({ .Name = "editor_selection", .Level = "golden_editor_selection.sscene",
                         .Commands = "+editor.select 05ade20000000001" });
}

// The ortho views draw the flat backdrop; a translucent surface over it must still
// blend over it rather than be painted out.
TEST(GoldenImage, AGlassMeshShowsOverTheOrthoBackdrop)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";
    CheckEditorCapture({ .Name = "editor_ortho_glass", .Level = "golden_editor_ortho_glass.sscene",
                         .Commands = "+set editor.view.arrangement 2" });
}

// The display transform against its own formula, through the forward pass and the
// output pass of the shipped host. It catches a transform applied twice or not at
// all whatever the other references say.
TEST(TonemapRamp, EachEmittedLevelLandsWhereTheFormulaSays)
{
    for (const float emitted : { 0.0f, 0.25f, 0.75f, 1.0f, 1.5f, 2.0f })
        CheckEmittedLevel(emitted, 1.0f);
}

TEST(TonemapRamp, ExposureScalesBeforeTheShoulder)
{
    CheckEmittedLevel(0.5f, 2.0f);
}

TEST(TonemapRamp, ABlendedSurfaceEmitsAtFullStrength)
{
    for (const float emitted : { 0.25f, 1.0f, 2.0f })
        CheckEmittedLevel(emitted, 1.0f, 0.1f);
}

TEST(MaterialShader, ARegisteredShaderDrawsWithTheMaterialsParams)
{
    for (const float coverage : { 1.0f, 0.1f })
        CheckEmittedLevel(0.0f, 1.0f, coverage,
                          R"("shader": "render_host.params_emit", "shader_params": [[1, 1, 1, 0.75]], )", 0.75f);
}

TEST(MaterialShader, AnUnregisteredNameDrawsTheBuiltInShading)
{
    CheckEmittedLevel(0.75f, 1.0f, 1.0f, R"("shader": "nobody.registered", )");
}

TEST(StillShot, ALevelThatDoesNotExistEndsTheRunWithoutAPicture)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the render host needs a GPU";
    const std::filesystem::path picture = std::filesystem::temp_directory_path() / "sencha_no_such_level.png";
    EXPECT_EQ(RunRenderHost({ .Name = "no_such_level", .Map = "levels/no_such_level" }, picture), 0);
    EXPECT_FALSE(std::filesystem::exists(picture));
}

// One scene covering as much of the renderer as a single frame can: cooked
// meshes and materials, the forward pass, spot and point shadows, the ambient
// hemisphere, the sky gradient, and the display transform.
TEST(GoldenImage, ShadowProbeSceneIsUnchanged)
{
    CheckScene({ .Name = "shadow_probe", .Map = "levels/shadow_probe" });
}

// Baked probes as the level's own files bring them in: the bounce in each room is its probes'.
TEST(GoldenImage, BakedProbesLightTheRoomsTheyStandIn)
{
    CheckScene({ .Name = "baked_probes", .Map = "levels/probe_spike",
                 .ExtraArgs = "+set render_host.camera.pose -7,2.2,2.5,-70,-5" });
}

// Debug lines from a simulation-side channel through extraction to the line
// pass: a square the scene's geometry may hide and a cross drawn over it.
TEST(GoldenImage, DebugLinesDrawOverTheScene)
{
    CheckScene({ .Name = "debug_lines", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.debug_lines 1" });
}

// Sorted flipbook puffs, additive sparks and half-additive squares in one stream,
// still (docs/renderer/particles.md, "Coverage").
TEST(GoldenImage, ParticlesDrawInTheScene)
{
    CheckScene({ .Name = "particles", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.particles asset://effects/golden_particles.sdata" });
}

// Flat, upright and still velocity-facing quads; a stretched quad moves, so
// extraction tests cover it (docs/renderer/particles.md, "Coverage").
TEST(GoldenImage, ParticleFacingDrawsFlatUprightAndStillQuads)
{
    CheckScene({ .Name = "particle_facing", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.particles asset://effects/golden_facing.sdata" });
}

// Still lit quads of three facings whose soft edges meet the floor
// (docs/renderer/particles.md, "Light", "Soft edges").
TEST(GoldenImage, LitSoftParticlesTakeTheScenesLight)
{
    CheckScene({ .Name = "particle_lit", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.particles asset://effects/golden_lit.sdata "
                              "+set render_host.particles.point [11,0,1] "
                              "+set render_host.camera.pose 11,1.2,4,0,-15" });
}

// A still ribbon and opaque cube chunks lit by the ambient hemisphere
// (docs/renderer/particles.md, "Coverage").
TEST(GoldenImage, ParticleRibbonsAndMeshesDrawStill)
{
    CheckScene({ .Name = "particle_ribbon_mesh", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.particles asset://effects/golden_ribbon_mesh.sdata" });
}

// A placed ParticleEmitter in a cooked level, started by the placement sweep and drawn
// through its turned frame; the level names a data asset, so it cooks through the editor.
TEST(GoldenImage, APlacedParticleEmitterDrawsFromItsCookedLevel)
{
    CheckScene({ .Name = "particle_emitter", .Map = "levels/golden_particle_emitter", .EditorCook = true });
}

// A rest-pose skinned mesh in a cooked level -- the P5 gate, permanent. The
// red two-box column resolves through SkinnedMeshCache: component, codec,
// cook, load, retain, extraction, and draw all have to hold for it to appear.
TEST(GoldenImage, ARestPoseSkinnedMeshDraws)
{
    CheckScene({ .Name = "skinned_rest", .Map = "levels/golden_skinned",
                 .EditorCook = true });
}

// The pose gate: a one-layer rig holds a one-second bend at 0.5s, a fixed pose
// the tick accumulator cannot vary, so every stage from clip to posed draw must
// tilt the upper box an eighth turn about its joint.
TEST(GoldenImage, AClipPosesASkinnedMesh)
{
    CheckScene({ .Name = "skinned_pose", .Map = "levels/golden_skinned_pose",
                 .EditorCook = true });
}

// Authored UI over a rendered scene: the first-pixels gate.
//
// Four panels chosen for what they can each break on their own. An opaque one
// says geometry, the surface projection, and the colour conversion all agree.
// A translucent one overlapping it says premultiplied-alpha blending is right
// where it is only visible -- where two things cross. A rounded one is the
// shape authored chrome is actually made of. And a fully transparent one over
// the opaque panel must vanish completely: if premultiplication is inverted
// anywhere along the path, it darkens what is underneath instead.
//
// The host is the second half of the proof. It builds its own UiService over
// the asset caches, drives update and extraction from its own system, and
// stages the render feature itself -- so this also says a plain Sencha
// application can put authored UI on screen without engine privilege.
TEST(GoldenImage, AuthoredUiDrawsOverTheScene)
{
    CheckScene({ .Name = "authored_ui", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.ui asset://ui/golden.rml" });
}

// A host image: pixels the host chooses at runtime, drawn where a document names
// them. The host leases a texture and publishes it by its bindless slot, the
// path an editor's views, thumbnails and previews take into authored UI.
TEST(GoldenImage, AHostImageDrawsWhereTheDocumentNamesIt)
{
    CheckScene({ .Name = "host_image", .Map = "levels/shadow_probe",
                 .ExtraArgs = "+set render_host.ui.picture asset://textures/dev/checker.png "
                              "+set render_host.ui asset://ui/golden_host.rml" });
}

// The same geometry through a blended default material: the transparent pass's
// pixel proof. If blend ever silently falls back to opaque again, this frame
// stops showing the background through the floor and the comparison fails.
TEST(GoldenImage, BlendedMaterialStillBlends)
{
    CheckScene({ .Name = "transparency", .Map = "levels/golden_transparency" });
}

namespace
{
// What the last settled frames of a crowd scene reported.
struct CrowdCounters
{
    double FirstPose = 0;
    double Refreshed = 0;
    double Held = 0;
    double Awaiting = 0;
    double BindFallback = 0;
    double PoseFailures = 0;
    double ScratchFailures = 0;
    double EssentialScratchFailures = 0;
    double PassesSkipped = 0;
    double InstancesDropped = 0;
};

// The per-frame counters a run of `scene` recorded, oldest first; none when it did not run to its end.
[[nodiscard]] JsonValue::Array RecordFrameCounters(GoldenScene scene)
{
    const std::filesystem::path capture = std::filesystem::temp_directory_path() / "sencha_crowd_capture.json";
    std::error_code ignored;
    std::filesystem::remove(capture, ignored);
    const std::string args = std::string(scene.ExtraArgs) + " +set render.profile.mode capture +set render.capture.output "
        + capture.string();
    scene.ExtraArgs = args.c_str();

    const std::filesystem::path image = ReferenceDir() / (std::string(scene.Name) + ".counters.png");
    if (!GenerateFixtures() || !ImportContent() || !CookScene(scene) || !RenderScene(scene, image))
        return {};
    std::filesystem::remove(image, ignored);

    std::ifstream file(capture, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::optional<JsonValue> root = JsonParse(text);
    if (!root.has_value() || root->Find("frames") == nullptr)
        return {};
    return root->Find("frames")->AsArray();
}

[[nodiscard]] std::optional<CrowdCounters> RunCrowd(const GoldenScene& scene)
{
    const JsonValue::Array frames = RecordFrameCounters(scene);
    if (frames.size() < 60)
        return std::nullopt;

    CrowdCounters out;
    const auto worst = [](double& slot, const JsonValue& frame, const char* key) {
        slot = std::max(slot, frame.Find(key)->AsNumber());
    };
    const JsonValue& last = frames.back();
    out.FirstPose = last.Find("skinned_first_pose_count")->AsNumber();
    out.Refreshed = last.Find("skinned_refreshed_count")->AsNumber();
    out.Held = last.Find("skinned_held_count")->AsNumber();
    out.Awaiting = last.Find("skinned_awaiting_first_pose_count")->AsNumber();
    for (std::size_t index = frames.size() - 60; index < frames.size(); ++index)
    {
        worst(out.BindFallback, frames[index], "skinned_bind_fallback_count");
        worst(out.PoseFailures, frames[index], "skinned_pose_failures_count");
        worst(out.ScratchFailures, frames[index], "scratch_alloc_failures_count");
        for (const char* key : { "scratch_skinning_palettes_failures_count", "scratch_forward_view_uniforms_failures_count",
                                 "scratch_forward_instance_data_failures_count", "scratch_ui_vertices_failures_count",
                                 "scratch_ui_indices_failures_count" })
            worst(out.EssentialScratchFailures, frames[index], key);
        worst(out.PassesSkipped, frames[index], "passes_skipped_count");
        worst(out.InstancesDropped, frames[index], "instances_dropped_count");
    }
    return out;
}

void ExpectNothingLost(const CrowdCounters& counters)
{
    EXPECT_EQ(counters.BindFallback, 0.0);
    EXPECT_EQ(counters.PoseFailures, 0.0);
    EXPECT_EQ(counters.ScratchFailures, 0.0);
    EXPECT_EQ(counters.PassesSkipped, 0.0);
    EXPECT_EQ(counters.InstancesDropped, 0.0);
}
} // namespace

// One past the old 64-dispatch limit: every rig must be posed.
TEST(GoldenImage, ACrowdPastTheOldDispatchLimitIsFullyPosed)
{
    CheckScene({ .Name = "skinned_crowd_65", .Map = "levels/golden_skinned_crowd_65", .EditorCook = true });
}

TEST(CrowdRendering, EveryInstanceWithinTheBudgetIsRefreshed)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display";
    const auto counters = RunCrowd({ .Name = "crowd_65", .Map = "levels/golden_skinned_crowd_65", .EditorCook = true });
    ASSERT_TRUE(counters.has_value());
    ExpectNothingLost(*counters);
    EXPECT_EQ(counters->Refreshed, 65.0);
    EXPECT_EQ(counters->Held, 0.0);
    EXPECT_EQ(counters->Awaiting, 0.0);
}

TEST(CrowdRendering, PastTheBudgetInstancesHoldAndNothingIsLost)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display";
    const auto counters = RunCrowd({ .Name = "crowd_256", .Map = "levels/golden_skinned_crowd_256", .EditorCook = true });
    ASSERT_TRUE(counters.has_value());
    ExpectNothingLost(*counters);
    EXPECT_EQ(counters->Refreshed, 128.0);
    EXPECT_EQ(counters->Held, 128.0);
    EXPECT_EQ(counters->Awaiting, 0.0);
}

TEST(CrowdRendering, ASmallerBudgetHoldsMoreAndStillLosesNothing)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display";
    const auto counters = RunCrowd({ .Name = "crowd_budget", .Map = "levels/golden_skinned_crowd_65",
                                     .EditorCook = true, .Environment = "SENCHA_SKINNED_DISPATCHES=8" });
    ASSERT_TRUE(counters.has_value());
    ExpectNothingLost(*counters);
    EXPECT_EQ(counters->Refreshed, 8.0);
    EXPECT_EQ(counters->Held, 57.0);
}

TEST(CrowdRendering, ASmallSliceLosesOnlyOptionalWork)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display";
    const auto counters = RunCrowd({ .Name = "crowd_small_slice", .Map = "levels/golden_skinned_crowd_256",
                                     .EditorCook = true, .Environment = "SENCHA_FRAME_SCRATCH_BYTES=1048576" });
    ASSERT_TRUE(counters.has_value());
    EXPECT_EQ(counters->EssentialScratchFailures, 0.0);
    EXPECT_EQ(counters->PassesSkipped, 0.0);
    EXPECT_EQ(counters->InstancesDropped, 0.0);
    EXPECT_EQ(counters->Refreshed, 128.0);
}

// Linked views: docs/renderer/linked-views.md, "Golden figures", says what each
// image shows and what a broken one would show instead.

TEST(GoldenImage, ALinkSeenHeadOnShowsItsFarSide)
{
    CheckScene({ .Name = "linked_head_on", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link head_on" });
}

TEST(GoldenImage, ALinkWhoseEndIsTurnedShowsItsFarSideTurnedWithIt)
{
    CheckScene({ .Name = "linked_oblique", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link oblique" });
}

TEST(GoldenImage, ALinkSeenNearlyEdgeOnStillShowsItsFarSide)
{
    CheckScene({ .Name = "linked_grazing", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link grazing" });
}

TEST(GoldenImage, ALinkAPixelAcross)
{
    CheckScene({ .Name = "linked_one_pixel", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link one_pixel" });
}

TEST(GoldenImage, ALinkFillingTheScreen)
{
    CheckScene({ .Name = "linked_full_screen", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link full_screen" });
}

TEST(GoldenImage, NothingBehindTheExitPlaneShowsThroughALink)
{
    CheckScene({ .Name = "linked_exit_plane", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link exit_plane" });
}

TEST(GoldenImage, ALinkSeenThroughALinkPastTheDepthLimitShowsTheFlatSurface)
{
    CheckScene({ .Name = "linked_through_link", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link link_through_link +set render.linked_views.max_depth 1" });
}

TEST(GoldenImage, ALinkSeenThroughALinkShowsItsFarSide)
{
    CheckScene({ .Name = "linked_nested", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link link_through_link +set render.linked_views.max 4 "
                              "+set render.linked_views.max_depth 2" });
}

TEST(GoldenImage, FacingEndsShowACorridorAsDeepAsTheBudget)
{
    CheckScene({ .Name = "linked_corridor", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link corridor +set render.linked_views.max 4 "
                              "+set render.linked_views.max_depth 4" });
}

TEST(GoldenImage, ACorridorOnABudgetOfOneViewShowsOneLevel)
{
    CheckScene({ .Name = "linked_corridor_budget_1", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link corridor +set render.linked_views.max 1 "
                              "+set render.linked_views.max_depth 4" });
}

TEST(GoldenImage, NestedLinkedViewsAtHalfScale)
{
    CheckScene({ .Name = "linked_corridor_half_scale", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link corridor +set render.linked_views.max 4 "
                              "+set render.linked_views.max_depth 4 +set render.linked_views.scale 0.5" });
}

TEST(GoldenImage, ParticlesAreDrawnInALinkedView)
{
    CheckScene({ .Name = "linked_particles", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.particles asset://effects/golden_particles.sdata "
                              "+set render_host.particles.point [40,1.6,2.5] +set render_host.link particles" });
}

// The burst moves, so each frame claims the same clamped 5 ms (frames are 16.7 ms apart) and the steps repeat exactly.
TEST(GoldenImage, ABurstThroughALinkSeenFromTheNearSide)
{
    CheckScene({ .Name = "linked_particles_through", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.particles asset://effects/golden_through_link.sdata "
                              "+set render_host.particles.point [0,2,5] +set render_host.particles.normal [0,0,-1] "
                              "+set render_host.link particles +set r.target_fps 60 +set time.max_frame_delta 0.005" });
}

TEST(GoldenImage, AShadowedLightOnTheFarSideOfALink)
{
    CheckScene({ .Name = "linked_far_shadow", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link far_shadow" });
}

TEST(GoldenImage, ALinkThatCarriesLiveLightLightsItsFarSide)
{
    CheckScene({ .Name = "linked_light_through", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link light_through" });
}

TEST(GoldenImage, ALightCarriedThroughALinkCastsTheShadowsOfBothRooms)
{
    CheckScene({ .Name = "linked_light_shadows", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link light_shadows +set render_host.camera.pose 45,3.5,5,61,-26" });
}

TEST(GoldenImage, AWallBeforeALinkKeepsTheLightBehindItOutOfTheFarRoom)
{
    CheckScene({ .Name = "linked_light_blocked", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link light_blocked +set render_host.camera.pose 45,3.5,5,61,-26" });
}

TEST(GoldenImage, AnOpeningOnASolidWallLetsAShadowedLightThrough)
{
    CheckScene({ .Name = "linked_light_flush", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link light_flush +set render_host.camera.pose 4.9,3.1,0.2,170,-16" });
}

TEST(GoldenImage, ALinkPastTheViewCapShowsTheFlatSurface)
{
    CheckScene({ .Name = "linked_cap_zero", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link head_on +set render.linked_views.max 0" });
}

TEST(GoldenImage, ALinkedViewAtHalfScale)
{
    CheckScene({ .Name = "linked_half_scale", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link head_on +set render.linked_views.scale 0.5" });
}

TEST(GoldenImage, ALinkedViewChangedWhileLiveRecovers)
{
    CheckScene({ .Name = "linked_lifecycle", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link lifecycle" });
}

TEST(GoldenImage, AMoverHalfwayThroughALinkIsDrawnAsTwoHalves)
{
    CheckScene({ .Name = "linked_straddle_head_on", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_head_on" });
}

TEST(GoldenImage, AMoverTurningUprightHalfwayThroughALinkIsDrawnAsTwoHalves)
{
    CheckScene({ .Name = "linked_straddle_leaning", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_leaning" });
}

TEST(GoldenImage, AMoverHalfwayThroughATurnedLinkIsDrawnAsTwoHalves)
{
    CheckScene({ .Name = "linked_straddle_oblique", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_oblique" });
}

TEST(GoldenImage, AFirstPersonBodyHalfwayThroughALinkShowsNeitherHalf)
{
    CheckScene({ .Name = "linked_own_body_head_on", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link own_body_head_on" });
}

TEST(GoldenImage, AFirstPersonBodysFarHalfComesOutOfAnExitInSight)
{
    CheckScene({ .Name = "linked_own_body_exit_in_sight", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link own_body_exit_in_sight" });
}

// Without clip distances the halves discard behind their planes. The hardware's clipped
// triangles interpolate a few edge pixels one level apart, so it keeps its own reference.
TEST(GoldenImage, AMoverHalfwayThroughALinkIsDrawnByDiscarding)
{
    CheckScene({ .Name = "linked_straddle_head_on_discard", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_head_on", .Environment = "SENCHA_CLIP_DISTANCE=0" });
}

TEST(GoldenImage, AnEyeInsideTheNearDistanceOfAFlushLinkSeesOnlyItsFarSide)
{
    CheckScene({ .Name = "linked_flush_near_head_on", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.camera.pose 3.75,2,3.95,180,0" });
}

TEST(GoldenImage, AnEyeInsideTheNearDistanceOfAFlushLinkSeesItsFarSideAtAnAngle)
{
    CheckScene({ .Name = "linked_flush_near_oblique", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.camera.pose 3.4,2.2,3.95,130,-10" });
}

TEST(GoldenImage, AnEyeOnTheFlushLinksPlaneSeesOnlyItsFarSide)
{
    CheckScene({ .Name = "linked_flush_on_plane", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.camera.pose 3.75,2,4,180,0" });
}

TEST(GoldenImage, AWallCoplanarWithALinkNeverDrawsOverIt)
{
    CheckScene({ .Name = "linked_flush_coplanar", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.camera.pose 0,2.4,2.5,248,-5" });
}

TEST(GoldenImage, AWallCoplanarWithALinkFarFromTheOriginNeverDrawsOverIt)
{
    CheckScene({ .Name = "linked_flush_far", .Map = "levels/golden_linked_far",
                 .ExtraArgs = "+set render_host.link flush_far +set render_host.camera.pose 208.15,1.37,-57.64,276,-4" });
}

TEST(GoldenImage, AWallCoplanarWithALinkFarFromTheOriginNeverDrawsOverItSeenAtAnAngle)
{
    CheckScene({ .Name = "linked_flush_far_oblique", .Map = "levels/golden_linked_far",
                 .ExtraArgs = "+set render_host.link flush_far +set render_host.camera.pose 208.83,1.8,-60.49,229,-3" });
}

TEST(GoldenImage, AMeshJustInFrontOfALinkDrawsOverIt)
{
    CheckScene({ .Name = "linked_flush_mesh_in_front", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.camera.pose 6.5,1.6,2.8,123,-8" });
}

// The cube's near half stands in the opening and the wall it stands against is cut away around it.
TEST(GoldenImage, ABodyHalfwayThroughAnOpeningOnASolidWallHasNoGapAtThePlane)
{
    CheckScene({ .Name = "linked_straddle_flush", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_flush +set render_host.camera.pose 0.6,2.9,2.6,246,-17.6" });
}

// Nothing stands behind these walls, so a pixel of the opening's edge that neither the wall nor
// the surface draws shows the clear colour.
TEST(GoldenImage, AnOpeningsEdgeHasNoGapSeenNearlyEdgeOn)
{
    CheckScene({ .Name = "linked_rim_near", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link free_wall +set render_host.camera.pose -11.847,61.105,-3.965,-101.37,-10.24 "
                              "+set render.linked_views.max 0 +set render.linked_views.fallback_r 1 "
                              "+set render.linked_views.fallback_g 0 +set render.linked_views.fallback_b 1" });
}

TEST(GoldenImage, AnOpeningsEdgeHasNoGapSeenNearlyEdgeOnFromAHundredMetres)
{
    CheckScene({ .Name = "linked_rim_far", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link free_wall +set render_host.camera.pose -98.993,60.023,-12.729,-96.83,0.16 "
                              "+set render.linked_views.max 0 +set render.linked_views.fallback_r 1 "
                              "+set render.linked_views.fallback_g 0 +set render.linked_views.fallback_b 1" });
}

// A wall half a millimetre off the opening's plane, seen at five degrees from half a metre, is cut so that no
// pixel between its edge and the surface is left to the clear colour.
TEST(GoldenImage, AWallHalfAMillimetreInFrontOfAnOpeningLeavesNoGapAtItsFarEdge)
{
    CheckScene({ .Name = "linked_rim_proud", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link free_wall_proud +set render_host.camera.pose -8.779,61.175,-3.403,68.09,0.95 "
                              "+set render.linked_views.max 0 +set render.linked_views.fallback_r 1 "
                              "+set render.linked_views.fallback_g 0 +set render.linked_views.fallback_b 1" });
}

TEST(GoldenImage, AWallHalfAMillimetreBehindAnOpeningLeavesNoGapAtItsNearEdge)
{
    CheckScene({ .Name = "linked_rim_sunk", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link free_wall_sunk +set render_host.camera.pose -9.732,61.175,-3.694,-102.09,0.95 "
                              "+set render.linked_views.max 0 +set render.linked_views.fallback_r 1 "
                              "+set render.linked_views.fallback_g 0 +set render.linked_views.fallback_b 1" });
}

TEST(GoldenImage, AnOpeningTwoKilometresFromTheOriginIsCutOutOfItsTiltedWall)
{
    CheckScene({ .Name = "linked_rim_far_out", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link free_wall_far_out "
                              "+set render_host.camera.pose 1409.925,59.44,-1415.209,-94.7,12.8 "
                              "+set render.linked_views.max 0 +set render.linked_views.fallback_r 1 "
                              "+set render.linked_views.fallback_g 0 +set render.linked_views.fallback_b 1" });
}

TEST(GoldenImage, ALinkReachingBehindTheEyeStaysBehindTheStoneInFrontOfIt)
{
    CheckScene({ .Name = "linked_arch_behind_eye", .Map = "levels/golden_linked_arch",
                 .ExtraArgs = "+set render_host.link arch +set render_host.camera.pose 0.3,1.6,0.68,0,27 "
                              "+set render.linked_views.max 0 +set render.linked_views.fallback_r 1 "
                              "+set render.linked_views.fallback_g 0 +set render.linked_views.fallback_b 1" });
}

// Decals: docs/renderer/decals.md, "Golden figures", says what each image shows and what a broken one
// would show instead.

TEST(GoldenImage, DecalsLieOnAWallRoundACornerAndOverOneAnother)
{
    CheckScene({ .Name = "decal_room", .Map = "levels/golden_decals",
                 .ExtraArgs = "+set render_host.camera.pose -2,1.8,4.4,-13,0" });
}

TEST(GoldenImage, ADecalThatGlowsDoesNotGlowWhereItIsClear)
{
    CheckScene({ .Name = "decal_glow", .Map = "levels/golden_decals",
                 .ExtraArgs = "+set render_host.camera.pose -0.6,1.8,2.7,90,0" });
}

TEST(GoldenImage, ADecalSeenAtAGrazingAngleDoesNotFlicker)
{
    CheckScene({ .Name = "decal_grazing_near", .Map = "levels/golden_decals",
                 .ExtraArgs = "+set render_host.camera.pose 40.5,1.7,4,12,0" });
}

TEST(GoldenImage, ADecalFiftyMetresAwayAtAGrazingAngleDoesNotFlicker)
{
    CheckScene({ .Name = "decal_grazing_50m", .Map = "levels/golden_decals",
                 .ExtraArgs = "+set render_host.camera.pose 50,3,4,11,0" });
}

TEST(GoldenImage, TrimACentimetreOffTheWallStandsOverADecal)
{
    CheckScene({ .Name = "decal_under_trim", .Map = "levels/golden_decals",
                 .ExtraArgs = "+set render_host.camera.pose 41.2,1.5,2.6,45,-6" });
}

TEST(GoldenImage, ADecalAcrossAnOpeningIsCutWithItsWall)
{
    CheckScene({ .Name = "decal_across_opening", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.decals across_opening "
                              "+set render_host.camera.pose 3,2.3,1.9,180,-4" });
}

TEST(GoldenImage, ADecalAcrossAnOpeningIsCutWithItsWallByDiscarding)
{
    CheckScene({ .Name = "decal_across_opening_discard", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link flush +set render_host.decals across_opening "
                              "+set render_host.camera.pose 3,2.3,1.9,180,-4",
                 .Environment = "SENCHA_CLIP_DISTANCE=0" });
}

TEST(GoldenImage, ADecalTwoKilometresFromTheOriginLiesOnItsTiltedWall)
{
    CheckScene({ .Name = "decal_far_out", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link free_wall_far_out +set render_host.decals far_out "
                              "+set render_host.camera.pose 1409.925,59.44,-1415.209,-94.7,12.8" });
}

TEST(GoldenImage, ADecalOnTheFarSideOfALinkShowsThroughIt)
{
    CheckScene({ .Name = "decal_through_link", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link head_on +set render_host.decals far_room" });
}

TEST(GoldenImage, MarksPileFadeAndEndWithTheirWall)
{
    CheckScene({ .Name = "marks_wall", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.marks wall +set render_host.camera.pose 3.4,1.9,7,0,0" });
}

TEST(GoldenImage, MarksOnAMoverHalfwayThroughALinkAreCutWithIt)
{
    CheckScene({ .Name = "marks_crate", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_head_on +set render_host.marks crate "
                              "+set render_host.camera.pose 2,2.6,4.9,66,-28" });
}

TEST(GoldenImage, MarksOnAMoverHalfwayThroughALinkAreCutWithItByDiscarding)
{
    CheckScene({ .Name = "marks_crate_discard", .Map = "levels/golden_linked_views",
                 .ExtraArgs = "+set render_host.link straddle_head_on +set render_host.marks crate "
                              "+set render_host.camera.pose 2,2.6,4.9,66,-28",
                 .Environment = "SENCHA_CLIP_DISTANCE=0" });
}

// A slice that leaves optional work nothing: the decals go, the wall, the link and its view do not.
TEST(DecalScratch, DecalsLostToAFullScratchCostNoLink)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display";
    const JsonValue::Array frames =
        RecordFrameCounters({ .Name = "decals_lost", .Map = "levels/golden_linked_views",
                              .ExtraArgs = "+set render_host.link head_on +set render_host.decals far_room",
                              .Environment = "SENCHA_FRAME_SCRATCH_BYTES=524288" });
    ASSERT_GT(frames.size(), 60u);
    const JsonValue& last = frames.back();
    EXPECT_GT(last.Find("decals_dropped_count")->AsNumber(), 0.0);
    EXPECT_EQ(last.Find("linked_views_drawn_count")->AsNumber(), 1.0);
    EXPECT_EQ(last.Find("linked_views_dropped_count")->AsNumber(), 0.0);
    EXPECT_EQ(last.Find("instances_dropped_count")->AsNumber(), 0.0);
    EXPECT_EQ(last.Find("passes_skipped_count")->AsNumber(), 0.0);
}

TEST(GoldenImage, OverdrawCountsDecals)
{
    CheckScene({ .Name = "decal_overdraw", .Map = "levels/golden_decals",
                 .ExtraArgs = "+set render_host.camera.pose -2,1.8,4.4,-13,0 "
                              "+set render.debug.view overdraw" });
}

// The decal is on a brush and the block behind it is a placed mesh, which Kyusu draws from a later queue.
TEST(GoldenImage, AMeshFromALaterQueueDoesNotCoverADecalInAViewport)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";
    CheckEditorCapture({ .Name = "editor_decal", .Level = "golden_editor_decal.sscene" });
}

// Placed decals before any cook: on a wall, round a pier's corner and on two blocks. The sign at the lower left is
// painted on a thin brush over a grimy block, which Kyusu draws from a later queue.
TEST(GoldenImage, KyusuShowsPlacedDecalsAsTheyAreEdited)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";
    CheckEditorCapture({ .Name = "editor_live_decals", .Level = "golden_editor_live_decals.sscene" });
}

// The room of golden_reflecting_surfaces around the camera a level opens with, never cooked.
TEST(GoldenImage, KyusuShowsTheReflectionsOfARoomAsItIsEdited)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";
    CheckEditorCapture({ .Name = "editor_reflections", .Level = "golden_editor_reflections.sscene",
                         .Commands = "+set r.target_fps 60" });
}

TEST(GoldenImage, AMeshFromALaterQueueDoesNotCoverADecalInALevelsPicture)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the golden images need a GPU to render against";
    const std::filesystem::path project =
        MakeProjectOf({ "levels/golden_editor_decal.sscene", "materials/decals/sign.smat", "materials/dev/blue.smat",
                        "materials/dev/plain.smat", "textures/decals/sign.png", "textures/decals/sign.png.meta",
                        "textures/dev/checker.png", "textures/dev/checker.png.meta", "meshes/dev/cube.smesh",
                        "meshes/dev/cube.smesh.meta" });
    CheckEditorCapture({ .Name = "editor_decal_picture", .Level = "golden_editor_decal.sscene",
                         .Commands = "+shelf.toggle", .Project = project, .FirstRow = kBelowShelfSearchRows });
    std::filesystem::remove_all(project);
}

// Shadows far from the origin: docs/renderer/shadows.md, "Far from the origin". A figure is drawn high over
// golden_linked_views and again kilometres from there, and the two pictures are compared with each other, not
// with a stored reference.
namespace
{
constexpr std::array kTwinDistances{ 2000.0, 10000.0, 50000.0 };

struct ShadowTwin
{
    const char* Figure;
    // render_host.camera.pose, measured from the figure's origin.
    const char* CameraPose;
    // At each of kTwinDistances, how many channels the shadows may move by more than 8 levels, per pixel of
    // the frame.
    std::array<double, kTwinDistances.size()> ChannelsMovedPerPixelAllowed;
};

// Clear of the level's rooms, and `distance` metres from there along a line off every axis.
[[nodiscard]] std::string TwinOrigin(double distance)
{
    std::array<char, 64> text{};
    std::snprintf(text.data(), text.size(), "%.2f,120,%.2f", distance * 0.6 + 0.37, -distance * 0.8 - 0.61);
    return text.data();
}

// The maps are still drawn and sampled, but darken nothing.
constexpr std::string_view kWithoutShadows = " +set render.shadow.darkness 0";

[[nodiscard]] std::optional<Image> RenderTwin(const ShadowTwin& twin, double distance, std::string_view settings)
{
    const std::string args = std::string("+set render_host.link ") + twin.Figure
        + " +set render_host.origin " + TwinOrigin(distance) + " +set render_host.camera.pose " + twin.CameraPose
        + std::string(settings);
    const GoldenScene scene{ .Name = twin.Figure, .Map = "levels/golden_linked_views", .ExtraArgs = args.c_str() };
    const std::filesystem::path capture =
        std::filesystem::temp_directory_path() / (std::string("sencha_twin_") + twin.Figure + ".png");
    if (!RenderScene(scene, capture))
        return std::nullopt;
    return LoadImageFromFile(capture.string());
}

struct TwinPictures
{
    Image Shadowed;
    Image Unshadowed;
};

// Levels a channel may move by before it counts.
constexpr int kMeaningfulLevels = 8;

// How the darkening, the unshadowed picture less the shadowed one, moved between twins, at the pixels whose
// unshadowed twins agree within kMeaningfulLevels. Where a mesh's or a light's edge moves the darkening moves
// with it, and that is left out; a shadow moving over still light is not.
struct ShadowMovement
{
    std::size_t PixelsUnderStillLight = 0;
    std::size_t ChannelsMoved = 0;
    int LargestLevelDifference = 0;
};

[[nodiscard]] ShadowMovement ShadowMovedUnderStillLight(const TwinPictures& near, const TwinPictures& far)
{
    const auto level = [](const Image& image, std::size_t byte) { return static_cast<int>(image.Pixels[byte]); };
    const auto darkening = [&](const TwinPictures& twin, std::size_t byte) {
        return level(twin.Unshadowed, byte) - level(twin.Shadowed, byte);
    };
    ShadowMovement movement;
    for (std::size_t pixel = 0; pixel * 4 < near.Unshadowed.Pixels.size(); ++pixel)
    {
        bool lightStill = true;
        for (std::size_t byte = pixel * 4; byte < pixel * 4 + 3; ++byte)
            lightStill = lightStill
                      && std::abs(level(near.Unshadowed, byte) - level(far.Unshadowed, byte)) <= kMeaningfulLevels;
        if (!lightStill)
            continue;
        ++movement.PixelsUnderStillLight;
        for (std::size_t byte = pixel * 4; byte < pixel * 4 + 3; ++byte)
        {
            const int moved = std::abs(darkening(near, byte) - darkening(far, byte));
            movement.LargestLevelDifference = std::max(movement.LargestLevelDifference, moved);
            if (moved > kMeaningfulLevels)
                ++movement.ChannelsMoved;
        }
    }
    return movement;
}

[[nodiscard]] std::optional<TwinPictures> RenderTwins(const ShadowTwin& twin, double distance)
{
    std::optional<Image> shadowed = RenderTwin(twin, distance, "");
    std::optional<Image> unshadowed = RenderTwin(twin, distance, kWithoutShadows);
    if (!shadowed.has_value() || !unshadowed.has_value() || shadowed->Width != unshadowed->Width
        || shadowed->Height != unshadowed->Height)
        return std::nullopt;
    return TwinPictures{ std::move(*shadowed), std::move(*unshadowed) };
}

[[nodiscard]] std::size_t ChannelsMovedPastEightLevels(const Comparison& comparison)
{
    return comparison.LevelHistogram[4] + comparison.LevelHistogram[5];
}

void PrintTwinComparison(const char* name, const Comparison& comparison)
{
    std::printf("    %-10s %8zu pixels differ, by at most %3d levels; %6zu channels by more than 8\n", name,
                comparison.DifferingPixels, comparison.LargestLevelDifference,
                ChannelsMovedPastEightLevels(comparison));
}

// The near twin must show a shadow, and each far twin must leave most of the frame to compare, or the
// comparison proves nothing.
constexpr double kTwinShareDarkenedAtLeast = 0.001;
constexpr double kTwinShareUnderStillLightAtLeast = 0.9;

[[nodiscard]] double ShareDarkened(const TwinPictures& twin)
{
    std::size_t darkened = 0;
    const std::size_t pixels = twin.Unshadowed.Pixels.size() / 4;
    for (std::size_t pixel = 0; pixel < pixels; ++pixel)
    {
        bool moved = false;
        for (std::size_t byte = pixel * 4; byte < pixel * 4 + 3; ++byte)
            moved = moved || twin.Unshadowed.Pixels[byte] - twin.Shadowed.Pixels[byte] > kMeaningfulLevels;
        darkened += moved ? 1 : 0;
    }
    return static_cast<double>(darkened) / static_cast<double>(pixels);
}

[[nodiscard]] double ShareUnderStillLight(const ShadowMovement& movement, const TwinPictures& twin)
{
    return static_cast<double>(movement.PixelsUnderStillLight) / static_cast<double>(twin.Unshadowed.Pixels.size() / 4);
}

void CheckShadowTwins(const ShadowTwin& twin)
{
    if (!DisplayAvailable())
        GTEST_SKIP() << "no display; the twins need a GPU to render against";
    ASSERT_TRUE(GenerateFixtures());
    ASSERT_TRUE(ImportContent());
    ASSERT_TRUE(CookScene({ .Name = twin.Figure, .Map = "levels/golden_linked_views" }));

    const std::optional<TwinPictures> atOrigin = RenderTwins(twin, 0.0);
    ASSERT_TRUE(atOrigin.has_value()) << "the twin at the origin produced no capture";
    std::printf("%s against its twin at the origin, %.3f of whose pixels the shadows darken:\n", twin.Figure,
                ShareDarkened(*atOrigin));
    EXPECT_GE(ShareDarkened(*atOrigin), kTwinShareDarkenedAtLeast) << twin.Figure << ": no shadow in sight";
    for (std::size_t index = 0; index < kTwinDistances.size(); ++index)
    {
        const double distance = kTwinDistances[index];
        const std::optional<TwinPictures> far = RenderTwins(twin, distance);
        ASSERT_TRUE(far.has_value()) << "the twin " << distance << " m out produced no capture";
        const Comparison shadowed = Compare(atOrigin->Shadowed, far->Shadowed);
        const Comparison unshadowed = Compare(atOrigin->Unshadowed, far->Unshadowed);
        ASSERT_TRUE(shadowed.SameSize && unshadowed.SameSize);
        const ShadowMovement shadow = ShadowMovedUnderStillLight(*atOrigin, *far);
        std::printf("  %.0f m\n", distance);
        PrintTwinComparison("shadowed", shadowed);
        PrintTwinComparison("unshadowed", unshadowed);
        std::printf("    %-10s %8zu pixels under still light; %6zu channels moved by more than 8, at most %3d levels\n",
                    "shadow", shadow.PixelsUnderStillLight, shadow.ChannelsMoved, shadow.LargestLevelDifference);
        EXPECT_GE(ShareUnderStillLight(shadow, *far), kTwinShareUnderStillLightAtLeast)
            << twin.Figure << " " << distance << " m from its twin: too little of the frame left to compare";
        EXPECT_LE(static_cast<double>(shadow.ChannelsMoved),
                  twin.ChannelsMovedPerPixelAllowed[index] * static_cast<double>(shadowed.TotalPixels))
            << twin.Figure << " " << distance << " m from its twin: the shadows moved";
    }
}
} // namespace

// Each allowance lies between what its figure measured and what it measured with every shadow lookup shifted
// 5 micrometres for each metre from the origin: docs/renderer/golden-images.md, "The shadow twins".
TEST(ShadowTwin, ASpotLightsShadowsHoldKilometresFromTheOrigin)
{
    CheckShadowTwins({ .Figure = "shadow_spot", .CameraPose = "3.5,3,4.5,28,-24",
                       .ChannelsMovedPerPixelAllowed = { 0.0001, 0.0001, 0.0005 } });
}

TEST(ShadowTwin, APointLightsShadowsHoldKilometresFromTheOrigin)
{
    CheckShadowTwins({ .Figure = "shadow_point", .CameraPose = "3.5,3,4.5,28,-24",
                       .ChannelsMovedPerPixelAllowed = { 0.0005, 0.0005, 0.0015 } });
}

TEST(ShadowTwin, ALightCarriedThroughALinkCastsItsShadowsKilometresFromTheOrigin)
{
    // Its strip of light meets the floor at a grazing angle, where a small shift moves the stairs of a long edge.
    CheckShadowTwins({ .Figure = "shadow_light_image", .CameraPose = "45,3.5,5,61,-26",
                       .ChannelsMovedPerPixelAllowed = { 0.007, 0.007, 0.007 } });
}

// The twins' measure on pictures made here, so it runs without a device.
namespace
{
// A 16 by 16 floor lit left of `lightEdge`, with a shadow over columns 4 to `shadowEnd`, rows 4 to 11.
TwinPictures LitFloor(int lightEdge, int shadowEnd)
{
    constexpr int kSide = 16;
    TwinPictures twin;
    for (Image* image : { &twin.Shadowed, &twin.Unshadowed })
    {
        image->Width = kSide;
        image->Height = kSide;
        image->Pixels.assign(kSide * kSide * 4, 255);
    }
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x)
        {
            const bool lit = x < lightEdge;
            const bool shadowed = lit && x >= 4 && x <= shadowEnd && y >= 4 && y <= 11;
            for (int channel = 0; channel < 3; ++channel)
            {
                const std::size_t byte = (static_cast<std::size_t>(y) * kSide + x) * 4 + channel;
                twin.Unshadowed.Pixels[byte] = lit ? 200 : 50;
                twin.Shadowed.Pixels[byte] = shadowed ? 50 : twin.Unshadowed.Pixels[byte];
            }
        }
    return twin;
}
} // namespace

TEST(ShadowTwinMeasure, ALightsEdgeMovingAPixelIsNotAShadowMoving)
{
    const ShadowMovement movement = ShadowMovedUnderStillLight(LitFloor(9, 12), LitFloor(10, 12));
    EXPECT_EQ(movement.ChannelsMoved, 0u);
    EXPECT_EQ(movement.PixelsUnderStillLight, 16u * 15u);
}

TEST(ShadowTwinMeasure, AShadowMovingAPixelUnderStillLightIsCounted)
{
    const ShadowMovement movement = ShadowMovedUnderStillLight(LitFloor(14, 10), LitFloor(14, 11));
    EXPECT_EQ(movement.ChannelsMoved, 8u * 3u);
    EXPECT_EQ(movement.LargestLevelDifference, 150);
}

TEST(ShadowTwinMeasure, AFigureWithNoShadowInSightIsNotCompared)
{
    EXPECT_LT(ShareDarkened(LitFloor(14, 3)), kTwinShareDarkenedAtLeast);
    EXPECT_GE(ShareDarkened(LitFloor(14, 10)), kTwinShareDarkenedAtLeast);
}

TEST(ShadowTwinMeasure, TwinsWhoseLightDiffersEverywhereAreNotCompared)
{
    const TwinPictures far = LitFloor(0, 10);
    const ShadowMovement movement = ShadowMovedUnderStillLight(LitFloor(16, 10), far);
    EXPECT_EQ(movement.ChannelsMoved, 0u);
    EXPECT_LT(ShareUnderStillLight(movement, far), kTwinShareUnderStillLightAtLeast);
}
