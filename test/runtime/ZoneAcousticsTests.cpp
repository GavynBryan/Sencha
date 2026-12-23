#include "../support/SidecarFiles.h"

#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace
{
class ZoneAcousticsTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Schema.Seal();
        Runtime = std::make_unique<RuntimeWorld>(Schema);
    }

    void AttachWithAcoustics(ZoneId zone, std::string surface = "Surface.Stone")
    {
        AttachZoneAcoustics(*Runtime, Runtime->AttachZone(zone), AcousticsOver(std::move(surface)));
    }

    void Detach(ZoneId zone)
    {
        ASSERT_TRUE(Runtime->RequestDetach(zone));
        Runtime->FlushLifecycleRequests();
        (void)Runtime->BeginResidencyProcessing();
        Runtime->FinalizeResidencyProcessing();
    }

    [[nodiscard]] const AcousticZones& Held() const
    {
        return *std::as_const(*Runtime).Entities().TryGetResource<AcousticZones>();
    }

    WorldComponentSchema Schema;
    std::unique_ptr<RuntimeWorld> Runtime;
    const ZoneId Hall{ 3 };
    const ZoneId Yard{ 9 };
};
} // namespace

TEST_F(ZoneAcousticsTest, AZonesAcousticsAreFoundByItsIdWhileItIsAttached)
{
    AttachWithAcoustics(Hall);
    AttachWithAcoustics(Yard);
    const LoadedAcousticZone* hall = Held().Find(Hall);
    ASSERT_NE(hall, nullptr);
    EXPECT_EQ(FindAcousticNode(hall->Zone, { 1.0f, 1.0f, 1.0f }), 0u);
    EXPECT_NE(hall, Held().Find(Yard));

    ASSERT_NO_FATAL_FAILURE(Detach(Hall));
    EXPECT_EQ(Held().Find(Hall), nullptr);
    EXPECT_NE(Held().Find(Yard), nullptr);
    AttachWithAcoustics(Hall);
    EXPECT_NE(Held().Find(Hall), nullptr);
}

TEST_F(ZoneAcousticsTest, AZoneCookedWithoutAnyHasNone)
{
    AttachWithAcoustics(Yard);
    (void)Runtime->AttachZone(Hall);
    EXPECT_EQ(Held().Find(Hall), nullptr);
    EXPECT_EQ(Held().Count(), 1u);
}

TEST_F(ZoneAcousticsTest, ARefusedImportLeavesNone)
{
    AttachZoneAcoustics(*Runtime, Runtime->BeginZoneImport(Hall), AcousticsOver("Surface.Stone"));
    EXPECT_EQ(Held().Count(), 1u);
    ASSERT_TRUE(Runtime->CancelZoneImport(Hall));
    EXPECT_EQ(Held().Count(), 0u);
}

TEST_F(ZoneAcousticsTest, AWorldCanCloseWithItsZonesStillAttached)
{
    AttachWithAcoustics(Hall);
    AttachWithAcoustics(Yard);
    Runtime.reset();
}

TEST_F(ZoneAcousticsTest, SurfacesNameTheTagsTheGameDeclares)
{
    auto& tags = Runtime->Entities().AddResource<GameplayTagRegistry>();
    const GameplayTagId stone = tags.RegisterTag("Surface.Stone").value();
    AttachWithAcoustics(Hall);
    AttachWithAcoustics(Yard, "Surface.Cheese");
    EXPECT_EQ(Held().Find(Hall)->SurfaceTags, (std::vector<GameplayTagId>{ {}, stone }));
    EXPECT_EQ(Held().Find(Yard)->SurfaceTags, std::vector<GameplayTagId>(2));
}
