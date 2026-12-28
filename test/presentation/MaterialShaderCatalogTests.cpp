#include <gtest/gtest.h>

#include <render/EngineMaterialShaders.h>
#include <render/MaterialShaderCatalog.h>
#include <shaders/kMeshForwardFragSpv.h>
#include <shaders/kMeshForwardVertSpv.h>
#include <shaders/kMeshPolishedFragSpv.h>
#include <shaders/kSenchaFluidMirroredFragSpv.h>
#include <shaders/kSenchaFluidSurfaceFragSpv.h>
#include <shaders/kSenchaFluidSurfaceVertSpv.h>

#include <array>
#include <cstdint>
#include <span>

namespace
{
    MaterialShaderDesc Desc(std::string_view name, const std::uint32_t* words, std::size_t count)
    {
        return MaterialShaderDesc{ .Name = name, .FragmentSpirv = std::span<const std::uint32_t>(words, count) };
    }
}

TEST(MaterialShaderCatalog, AcceptsAShaderWrittenAgainstTheMeshInterface)
{
    MaterialShaderCatalog catalog;
    const MaterialShaderId id =
        catalog.Register(Desc("forward", kMeshForwardFragSpv, kMeshForwardFragSpvWordCount));
    EXPECT_TRUE(id.IsValid());
    EXPECT_EQ(catalog.Find("forward"), id);
    EXPECT_TRUE(catalog.Refusals().empty());
}

// A vertex shader reads the mesh attributes, which the vertex stage never outputs.
TEST(MaterialShaderCatalog, RefusesAShaderReadingInputsTheVertexStageDoesNotWrite)
{
    MaterialShaderCatalog catalog;
    EXPECT_FALSE(catalog.Register(Desc("vertex", kMeshForwardVertSpv, kMeshForwardVertSpvWordCount)).IsValid());
    ASSERT_EQ(catalog.Refusals().size(), 1u);
    EXPECT_EQ(catalog.Refusals()[0],
              "material shader 'vertex' refused: it reads an input its vertex stage does not write");
}

TEST(MaterialShaderCatalog, AShaderWithItsOwnVertexStageMayReadWhatThatWrites)
{
    const std::span<const std::uint32_t> fragment{ kSenchaFluidSurfaceFragSpv, kSenchaFluidSurfaceFragSpvWordCount };
    const std::span<const std::uint32_t> vertex{ kSenchaFluidSurfaceVertSpv, kSenchaFluidSurfaceVertSpvWordCount };
    MaterialShaderCatalog catalog;
    EXPECT_FALSE(catalog.Register({ .Name = "alone", .FragmentSpirv = fragment }).IsValid());
    EXPECT_TRUE(catalog.Register({ .Name = "moved",
                                   .FragmentSpirv = fragment,
                                   .VertexSpirv = vertex,
                                   .VertexClipDistanceSpirv = vertex })
                    .IsValid());
    ASSERT_EQ(catalog.Refusals().size(), 1u);
    EXPECT_EQ(catalog.Refusals()[0],
              "material shader 'alone' refused: it reads an input its vertex stage does not write");
}

// A mesh drawn in part would otherwise stand still beside its other part.
TEST(MaterialShaderCatalog, RefusesAVertexStageWithoutItsClippedVariant)
{
    MaterialShaderCatalog catalog;
    const std::span<const std::uint32_t> vertex{ kSenchaFluidSurfaceVertSpv, kSenchaFluidSurfaceVertSpvWordCount };
    MaterialShaderDesc desc = Desc("whole", kMeshForwardFragSpv, kMeshForwardFragSpvWordCount);
    desc.VertexSpirv = vertex;
    EXPECT_FALSE(catalog.Register(desc).IsValid());
    ASSERT_EQ(catalog.Refusals().size(), 1u);
    EXPECT_EQ(catalog.Refusals()[0],
              "material shader 'whole' refused: it has one of its two vertex stages and not the other");
}

TEST(MaterialShaderCatalog, RefusesWordsThatAreNotSpirv)
{
    MaterialShaderCatalog catalog;
    const std::array<std::uint32_t, 6> words{ 1, 2, 3, 4, 5, 6 };
    EXPECT_FALSE(catalog.Register(Desc("noise", words.data(), words.size())).IsValid());
    ASSERT_EQ(catalog.Refusals().size(), 1u);
    EXPECT_EQ(catalog.Refusals()[0], "material shader 'noise' refused: it is not SPIR-V");
}

TEST(MaterialShaderCatalog, AReplacedCatalogIsToldApartFromTheOneItReplaced)
{
    MaterialShaderCatalog catalog;
    const std::uint64_t first = catalog.Stamp();
    catalog = MaterialShaderCatalog{};
    EXPECT_NE(catalog.Stamp(), first);
}

TEST(MaterialShaderCatalog, HoldsTheEnginesOwnShadersBeforeAGameAddsToIt)
{
    MaterialShaderCatalog catalog;
    RegisterEngineMaterialShaders(catalog);
    EXPECT_TRUE(catalog.Refusals().empty());
    const MaterialShaderType* surface = catalog.Get(catalog.Find(kFluidSurfaceShaderName));
    ASSERT_NE(surface, nullptr);
    EXPECT_TRUE(surface->Reads.Depth);
}

namespace
{
MaterialShaderDesc FluidWithMirroredStage()
{
    const std::span<const std::uint32_t> vertex{ kSenchaFluidSurfaceVertSpv, kSenchaFluidSurfaceVertSpvWordCount };
    return { .Name = "mirror",
             .FragmentSpirv = { kSenchaFluidSurfaceFragSpv, kSenchaFluidSurfaceFragSpvWordCount },
             .Reads = { .Depth = true, .Color = true },
             .VertexSpirv = vertex,
             .VertexClipDistanceSpirv = vertex,
             .MirroredFragmentSpirv = { kSenchaFluidMirroredFragSpv, kSenchaFluidMirroredFragSpvWordCount } };
}
} // namespace

// The image it reads is drawn by its own stage, so without one there is nothing to ask for.
TEST(MaterialShaderCatalog, AShaderReadsTheMirroredImageExactlyWhenItHasTheStageThatDrawsIt)
{
    MaterialShaderCatalog catalog;
    MaterialShaderDesc desc = FluidWithMirroredStage();
    const MaterialShaderType* with = catalog.Get(catalog.Register(desc));
    ASSERT_NE(with, nullptr);
    EXPECT_TRUE(with->Reads.Mirrored);

    desc.Name = "plain";
    desc.MirroredFragmentSpirv = {};
    desc.Reads.Mirrored = true;
    const MaterialShaderType* without = catalog.Get(catalog.Register(desc));
    ASSERT_NE(without, nullptr);
    EXPECT_FALSE(without->Reads.Mirrored);
}

TEST(MaterialShaderCatalog, RefusesAMirroredStageThatCouldNotDraw)
{
    MaterialShaderCatalog catalog;
    MaterialShaderDesc blind = FluidWithMirroredStage();
    blind.Name = "blind";
    blind.Reads.Color = false;
    EXPECT_FALSE(catalog.Register(blind).IsValid());

    MaterialShaderDesc unfed = FluidWithMirroredStage();
    unfed.Name = "unfed";
    unfed.FragmentSpirv = { kMeshForwardFragSpv, kMeshForwardFragSpvWordCount };
    unfed.VertexSpirv = {};
    unfed.VertexClipDistanceSpirv = {};
    EXPECT_FALSE(catalog.Register(unfed).IsValid());

    ASSERT_EQ(catalog.Refusals().size(), 2u);
    EXPECT_EQ(catalog.Refusals()[0], "material shader 'blind' refused: it has a mirrored stage, and does not read "
                                     "the scene's depth and colour");
    EXPECT_EQ(catalog.Refusals()[1],
              "material shader 'unfed' refused: it reads an input its vertex stage does not write");
}

TEST(MaterialShaderCatalog, KeepsAPolishedStageItCanFeedAndRefusesOneItCannot)
{
    MaterialShaderCatalog catalog;
    MaterialShaderDesc desc{ .Name = "tiles",
                             .FragmentSpirv = { kMeshForwardFragSpv, kMeshForwardFragSpvWordCount },
                             .PolishedFragmentSpirv = { kMeshPolishedFragSpv, kMeshPolishedFragSpvWordCount } };
    const MaterialShaderType* tiles = catalog.Get(catalog.Register(desc));
    ASSERT_NE(tiles, nullptr);
    EXPECT_EQ(tiles->PolishedFragmentSpirv.size(), kMeshPolishedFragSpvWordCount);

    desc.Name = "unfed";
    desc.PolishedFragmentSpirv = { kSenchaFluidSurfaceFragSpv, kSenchaFluidSurfaceFragSpvWordCount };
    EXPECT_FALSE(catalog.Register(desc).IsValid());
    ASSERT_EQ(catalog.Refusals().size(), 1u);
    EXPECT_EQ(catalog.Refusals()[0],
              "material shader 'unfed' refused: it reads an input its vertex stage does not write");
}
