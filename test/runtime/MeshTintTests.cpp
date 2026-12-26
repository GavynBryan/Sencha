#include "DecalMarkScene.h"
#include "GeneratedVerbCall.h"
#include "LinkedViewTestScene.h"

#include <authored/AuthoredValue.h>
#include <math/Rgb9e5.h>
#include <render/MeshTintVerbs.h>
#include <render/MeshTints.h>
#include <render/PackedColor.h>
#include <render/extract/RenderExtractionSystem.h>
#include <time/SimClock.h>

#include <gtest/gtest.h>

#include <cmath>

namespace
{
constexpr std::uint64_t kStart = 100;
constexpr double kTick = 1.0 / 60.0;
constexpr Vec3d kRed{ 1.0f, 0.0f, 0.0f };
constexpr Vec3d kBlue{ 0.0f, 0.0f, 1.0f };

float CoverageOf(PackedMeshTint tint)
{
    return static_cast<float>(tint.Covering >> 24) / 255.0f;
}

float SquaredByte(std::uint32_t packed, int channel)
{
    const float value = static_cast<float>((packed >> (8 * channel)) & 0xFFu) / 255.0f;
    return value * value;
}

struct TintScene : DecalMarkScene
{
    MeshTints& Tints = Entities.AddResource<MeshTints>();
    EntityId Wall = PlaceWall();
    LeaseOwner Holder{ .Entity = Entities.CreateEntity(), .Key = 1 };

    void Hold(const MeshTint& tint, std::uint64_t tick, EffectEnvelope envelope = {})
    {
        Tints.Hold({ .Entity = Wall, .Tint = tint, .Envelope = envelope }, tick, kTick, Holder);
    }

    void Flash(EntityId entity, const MeshTint& tint, EffectEnvelope envelope, std::uint64_t tick = kStart)
    {
        Tints.Flash({ .Entity = entity, .Tint = tint, .Envelope = envelope }, tick, kTick);
    }

    // `seconds` after what kStart began.
    PackedMeshTint At(double seconds)
    {
        const double ticks = seconds / kTick;
        const double whole = std::floor(ticks + 1.0e-9);
        Tints.Update(Entities, { .Tick = kStart + 1 + static_cast<std::uint64_t>(whole),
                                 .Alpha = std::max(0.0, ticks - whole),
                                 .TickSeconds = kTick });
        return Tints.On(Wall);
    }

    [[nodiscard]] RenderExtractCaches Caches() const
    {
        return { .Meshes = Meshes,
                 .Materials = Materials,
                 .MaterialSets = MaterialSets,
                 .SkinnedMeshes = &SkinnedMeshes,
                 .Marks = &Marks,
                 .Tints = &Tints };
    }
};

StoragePartitionSet TheRoom()
{
    StoragePartitionSet set;
    set.Add(PersistentStoragePartition);
    return set;
}
} // namespace

TEST(MeshTint, OneLaidOverAnotherHidesAsMuchOfItAsItCovers)
{
    const MeshTint both = TintOver(MeshTint::Of(kRed, 0.25f, 2.0f), MeshTint::Of(kBlue, 1.0f, 1.0f));
    EXPECT_FLOAT_EQ(both.Coverage, 1.0f);
    EXPECT_FLOAT_EQ(both.Covering.X, 0.25f);
    EXPECT_FLOAT_EQ(both.Covering.Z, 0.75f);
    EXPECT_FLOAT_EQ(both.Glow.X, 2.0f) << "light adds up";
    EXPECT_FLOAT_EQ(both.Glow.Z, 1.0f);
}

TEST(MeshTint, NoTintPacksToZeroAndAFullOneComesBackWhole)
{
    EXPECT_EQ(Packed(MeshTint{}), PackedMeshTint{});
    const PackedMeshTint packed = Packed(MeshTint::Of(Vec3d(1.0f, 0.02f, 0.5f), 1.0f, 3.0f));
    EXPECT_FLOAT_EQ(CoverageOf(packed), 1.0f);
    EXPECT_FLOAT_EQ(SquaredByte(packed.Covering, 0), 1.0f);
    EXPECT_NEAR(SquaredByte(packed.Covering, 1), 0.02f, 0.002f);
    EXPECT_NEAR(SquaredByte(packed.Covering, 2), 0.5f, 0.004f);
    EXPECT_NEAR(DecodeRgb9e5(packed.Glow).X, 3.0f, 0.02f);
}

TEST(MeshTints, AFlashIsWholeAtOnceThenFadesAndIsGone)
{
    TintScene scene;
    scene.Flash(scene.Wall, MeshTint::Of(kRed, 1.0f, 4.0f), { .Release = 0.2f });
    EXPECT_FLOAT_EQ(CoverageOf(scene.At(0.0)), 1.0f);
    EXPECT_NEAR(CoverageOf(scene.At(0.1)), 0.5f, 0.01f);
    EXPECT_NEAR(DecodeRgb9e5(scene.At(0.1).Glow).X, 2.0f, 0.02f);
    EXPECT_EQ(scene.At(0.21), PackedMeshTint{});
    EXPECT_EQ(scene.Tints.FlashCount(), 0u);
}

TEST(MeshTints, AFlashLiesOverWhatIsHeldEvenWhenItIsTheOlder)
{
    TintScene scene;
    scene.Flash(scene.Wall, MeshTint::Of(kRed, 1.0f, 0.0f), { .Hold = 1.0f });
    scene.Hold(MeshTint::Of(kBlue, 1.0f, 0.0f), kStart);
    const PackedMeshTint shown = scene.At(0.0);
    EXPECT_FLOAT_EQ(SquaredByte(shown.Covering, 0), 1.0f);
    EXPECT_FLOAT_EQ(SquaredByte(shown.Covering, 2), 0.0f);
}

TEST(MeshTints, HeldAgainItEasesFromWhatItShowsToTheNewTint)
{
    TintScene scene;
    scene.Hold(MeshTint::Of(kRed, 0.2f, 0.0f), kStart, { .Attack = 0.1f });
    EXPECT_FLOAT_EQ(CoverageOf(scene.At(0.0)), 0.0f);
    EXPECT_NEAR(CoverageOf(scene.At(1.0)), 0.2f, 0.005f);

    scene.Hold(MeshTint::Of(kRed, 0.8f, 0.0f), kStart + 60, { .Attack = 0.1f });
    EXPECT_NEAR(CoverageOf(scene.At(1.0)), 0.2f, 0.005f);
    EXPECT_NEAR(CoverageOf(scene.At(1.05)), 0.5f, 0.005f);
    EXPECT_NEAR(CoverageOf(scene.At(1.1)), 0.8f, 0.005f);
    EXPECT_EQ(scene.Tints.HeldCount(), 1u);
}

// A logic graph lets a hold go before it takes it again, in one tick.
TEST(MeshTints, LetGoAndTakenAgainInOneTickItEasesWithoutADip)
{
    for (const float release : { 0.0f, 0.5f })
    {
        TintScene scene;
        scene.Hold(MeshTint::Of(kRed, 0.6f, 0.0f), kStart, { .Release = release });
        EXPECT_NEAR(CoverageOf(scene.At(1.0)), 0.6f, 0.005f);
        scene.Tints.Release(scene.Holder, kStart + 60, kTick);
        scene.Hold(MeshTint::Of(kRed, 1.0f, 0.0f), kStart + 60, { .Attack = 0.1f, .Release = release });
        for (double t = 1.0; t < 1.2; t += kTick / 2.0)
            EXPECT_GE(CoverageOf(scene.At(t)), 0.595f) << "release " << release << " at " << t;
        EXPECT_NEAR(CoverageOf(scene.At(1.1)), 1.0f, 0.005f);
        EXPECT_EQ(scene.Tints.HeldCount(), 1u);
    }
}

TEST(MeshTints, AHolderThatTurnsToAnotherMeshLetsTheFirstFade)
{
    TintScene scene;
    const EntityId other = scene.PlaceWall();
    scene.Hold(MeshTint::Of(kRed, 1.0f, 0.0f), kStart, { .Release = 0.2f });
    scene.Tints.Hold({ .Entity = other, .Tint = MeshTint::Of(kRed, 1.0f, 0.0f), .Envelope = {} }, kStart + 60, kTick,
                     scene.Holder);
    EXPECT_NEAR(CoverageOf(scene.At(1.1)), 0.5f, 0.01f);
    EXPECT_FLOAT_EQ(CoverageOf(scene.Tints.On(other)), 1.0f);
    EXPECT_EQ(scene.At(1.21), PackedMeshTint{});
    EXPECT_FLOAT_EQ(CoverageOf(scene.Tints.On(other)), 1.0f);
}

TEST(MeshTints, OneOnAnEntityThatIsGoneIsDropped)
{
    TintScene scene;
    scene.Hold(MeshTint::Of(kRed, 1.0f, 0.0f), kStart);
    scene.Flash(scene.Wall, MeshTint::Of(kRed, 1.0f, 0.0f), { .Hold = 1.0f });
    scene.Entities.DestroyEntity(scene.Wall);
    EXPECT_EQ(scene.At(0.1), PackedMeshTint{});
    EXPECT_EQ(scene.Tints.HeldCount(), 0u);
    EXPECT_EQ(scene.Tints.FlashCount(), 0u);
}

TEST(MeshTints, PastTheLimitTheFlashThatEndsSoonestGivesWayAndNoHeldOneDoes)
{
    TintScene scene;
    const EntityId brief = scene.PlaceWall();
    scene.Hold(MeshTint::Of(kBlue, 1.0f, 0.0f), kStart);
    scene.Flash(brief, MeshTint::Of(kRed, 1.0f, 0.0f), { .Hold = 0.5f });
    const EntityId other = scene.PlaceWall();
    for (std::size_t i = 1; i < MeshTints::kMaxFlashes; ++i)
        scene.Flash(other, MeshTint::Of(kRed, 0.1f, 0.0f), { .Hold = 1.0f });
    (void)scene.At(0.0);
    EXPECT_EQ(scene.Tints.FlashCount(), MeshTints::kMaxFlashes);
    EXPECT_NE(scene.Tints.On(brief), PackedMeshTint{}) << "all of them fit";

    scene.Flash(other, MeshTint::Of(kRed, 0.1f, 0.0f), { .Hold = 1.0f });
    EXPECT_FLOAT_EQ(CoverageOf(scene.At(0.0)), 1.0f);
    EXPECT_EQ(scene.Tints.FlashCount(), MeshTints::kMaxFlashes);
    EXPECT_EQ(scene.Tints.On(brief), PackedMeshTint{});
}

TEST(MeshTints, PastTheLimitTheNewestFlashStillLiesOnTop)
{
    TintScene scene;
    const EntityId other = scene.PlaceWall();
    scene.Flash(other, MeshTint::Of(kRed, 1.0f, 0.0f), { .Hold = 0.1f });
    for (std::size_t i = 1; i < MeshTints::kMaxFlashes; ++i)
        scene.Flash(scene.Wall, MeshTint::Of(kRed, 1.0f, 0.0f), { .Hold = 1.0f });
    scene.Flash(scene.Wall, MeshTint::Of(kBlue, 1.0f, 0.0f), { .Hold = 1.0f });
    EXPECT_EQ(scene.At(0.0), Packed(MeshTint::Of(kBlue, 1.0f, 0.0f)));
}

TEST(MeshTints, UnderReducedFlashingAFlashRisesSlowlyAndDoesNotGlow)
{
    TintScene scene;
    scene.Tints.ReducedFlashing = true;
    scene.Flash(scene.Wall, MeshTint::Of(kRed, 1.0f, 8.0f), { .Release = 0.05f });
    EXPECT_EQ(scene.At(0.0), PackedMeshTint{});
    EXPECT_NEAR(CoverageOf(scene.At(kReducedFlashingRampSeconds / 2.0)), 0.5f, 0.01f);
    EXPECT_FLOAT_EQ(CoverageOf(scene.At(kReducedFlashingRampSeconds)), 1.0f);
    EXPECT_EQ(scene.At(kReducedFlashingRampSeconds).Glow, 0u);
}

TEST(MeshTintDraws, ATintIsOnTheMeshAndNotOnTheMarksOnIt)
{
    TintScene scene;
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(1.0f, 2.0f, 0.0f))));
    scene.Frame();
    scene.Hold(MeshTint::Of(kRed, 1.0f, 0.0f), kStart);
    const PackedMeshTint shown = scene.At(0.0);

    RenderQueue queue;
    RenderExtractionSystem extraction;
    extraction.Extract(scene.Entities, TheRoom(), scene.Caches(), LinkedViewTestScene::Eye(Vec3d(0.0f, 0.0f, 8.0f), 0.0f),
                       queue);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    ASSERT_EQ(queue.Decals().size(), 1u);
    EXPECT_EQ(queue.Opaque()[0].Tint, shown);
    EXPECT_NE(shown, PackedMeshTint{});
    EXPECT_EQ(queue.Decals()[0].Tint, PackedMeshTint{});
}

TEST(MeshTintDraws, ARoomsPictureForReflectionsShowsNoTint)
{
    TintScene scene;
    scene.Entities.TryGet<StaticMeshComponent>(scene.Wall)->AffectsBakedLighting = true;
    scene.Frame();
    scene.Hold(MeshTint::Of(kRed, 1.0f, 0.0f), kStart);
    (void)scene.At(0.0);
    RenderQueue picture;
    RenderExtractionSystem extraction;
    extraction.ExtractStill(scene.Entities, TheRoom(), scene.Caches(),
                            LinkedViewTestScene::Eye(Vec3d(0.0f, 0.0f, 8.0f), 0.0f), picture);
    ASSERT_EQ(picture.Opaque().size(), 1u);
    EXPECT_EQ(picture.Opaque()[0].Tint, PackedMeshTint{});
}

namespace
{
struct TintVerbScene : TintScene
{
    FixedSimulationLoop Clock{ kTick };
    MeshTintOperations Operations{ Entities, Clock };

    VerbAdmission Step(std::string_view name, LeaseStep step, EntityId target, double red = 1.0)
    {
        AuthoredArguments arguments;
        const bool held = step != LeaseStep::None;
        arguments.Resize(held ? 6 : 7);
        arguments.Set(0, AuthoredValue::Entity(target));
        arguments.Set(1, AuthoredValue::Vector({ .Components = { red, 0.0, 0.0, 0.0 }, .Length = 3 }));
        arguments.Set(2, AuthoredValue::Float(0.5));
        for (std::size_t i = 3; i < (held ? 6u : 7u); ++i)
            arguments.Set(i, AuthoredValue::Float(0.0));
        if (!held)
            arguments.Set(5, AuthoredValue::Float(1.0));
        VerbInvocation invocation;
        invocation.Owner = Holder;
        invocation.Step = step;
        invocation.Tick = kStart;
        invocation.Arguments = &arguments;
        return CallGeneratedVerb(Operations, name, invocation).Status;
    }
};
} // namespace

TEST(MeshTintVerbs, FlashesAndHoldsAndLetsGo)
{
    TintVerbScene scene;
    const std::string_view flash = AuthoredApiDefinition<MeshTintOperations>::Name_Flash;
    const std::string_view hold = AuthoredApiDefinition<MeshTintOperations>::Name_Hold;
    EXPECT_EQ(scene.Step(flash, LeaseStep::None, scene.Wall), VerbAdmission::Accepted);
    EXPECT_NEAR(CoverageOf(scene.At(0.0)), 0.5f, 0.005f);
    EXPECT_EQ(scene.Step(hold, LeaseStep::Acquire, scene.Wall), VerbAdmission::Accepted);
    EXPECT_NEAR(CoverageOf(scene.At(0.0)), 0.75f, 0.005f);
    EXPECT_EQ(scene.Step(hold, LeaseStep::Release, scene.Wall), VerbAdmission::Accepted);
    EXPECT_NEAR(CoverageOf(scene.At(0.1)), 0.5f, 0.005f);
}

TEST(MeshTintVerbs, AreRefusedOnAnEntityWithNoMeshAndKeepWhatWasHeld)
{
    TintVerbScene scene;
    const EntityId bare = scene.Entities.CreateEntity();
    const std::string_view hold = AuthoredApiDefinition<MeshTintOperations>::Name_Hold;
    ASSERT_EQ(scene.Step(hold, LeaseStep::Acquire, scene.Wall), VerbAdmission::Accepted);
    const PackedMeshTint held = scene.At(0.1);
    EXPECT_EQ(scene.Step(hold, LeaseStep::Acquire, bare), VerbAdmission::Refused);
    EXPECT_NE(held, PackedMeshTint{});
    EXPECT_EQ(scene.At(0.1), held) << "as every other machine still shows it";
    EXPECT_EQ(scene.Step(AuthoredApiDefinition<MeshTintOperations>::Name_Flash, LeaseStep::None, bare),
              VerbAdmission::Refused);
}

TEST(MeshTintVerbs, AreRefusedAColorBrighterThanWhite)
{
    TintVerbScene scene;
    const std::string_view flash = AuthoredApiDefinition<MeshTintOperations>::Name_Flash;
    EXPECT_EQ(scene.Step(flash, LeaseStep::None, scene.Wall, 1.5), VerbAdmission::InvalidArguments);
    EXPECT_EQ(scene.At(0.0), PackedMeshTint{});
}
