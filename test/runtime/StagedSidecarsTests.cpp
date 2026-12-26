#include "../support/SidecarFiles.h"

#include <app/StagedSidecars.h>
#include <core/assets/AssetCatalog.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

namespace
{
class StagedSidecarsTest : public ::testing::Test
{
protected:
    void Add(const AssetRef& ref, std::vector<std::byte> bytes, ContentMountId mount = {})
    {
        ASSERT_TRUE(Registry.Register(InMemory(ref, std::move(bytes), mount)));
    }

    void AddHall()
    {
        Add(Named.Collision->Shape, CollisionFileOf(std::byte{ 1 }));
        Add(*Named.Probes, ProbeFileOf({ ProbeVolumeOf(5) }));
        Add(*Named.Navigation, NavigationFileOf("navigation.profile.humanoid"));
        Add(*Named.Acoustics, EncodeAcousticZoneFile(AcousticsOver("surface.stone")));
    }

    [[nodiscard]] StagedSidecars Stage(const SmapSidecars& named) const
    {
        return StageSidecars(named, *Registry.CatalogSnapshot());
    }

    LoggingProvider Logging;
    AssetRegistry Registry{ Logging };
    const SmapSidecars Named = HallSidecars();
};
} // namespace

TEST_F(StagedSidecarsTest, ReadsThemAllThroughTheCatalog)
{
    ASSERT_NO_FATAL_FAILURE(AddHall());

    const StagedSidecars staged = Stage(Named);
    EXPECT_EQ(staged.Faults, std::vector<std::string>{});
    EXPECT_EQ(staged.CollisionShape, std::vector<std::byte>{ std::byte{ 1 } });
    ASSERT_TRUE(staged.Probes.has_value());
    EXPECT_EQ(staged.Probes->Volumes.at(0).Priority, 5);
    ASSERT_TRUE(staged.Navigation.has_value());
    EXPECT_EQ(staged.Navigation->Profiles.at(0).Name, "navigation.profile.humanoid");
    ASSERT_TRUE(staged.Acoustics.has_value());
    EXPECT_EQ(staged.Acoustics->SurfaceNames, (std::vector<std::string>{ "", "surface.stone" }));
    EXPECT_EQ(staged.Acoustics->Zone.Nodes.size(), 1u);
}

TEST_F(StagedSidecarsTest, ALaterMountReplacesOneSidecarAndLeavesTheRest)
{
    const ContentMountId game = Registry.AddMount("/content/game").value();
    const ContentMountId mod = Registry.AddMount("/content/mod").value();
    Add(Named.Collision->Shape, CollisionFileOf(std::byte{ 1 }), game);
    Add(*Named.Navigation, NavigationFileOf("navigation.profile.humanoid"), game);
    Add(Named.Collision->Shape, CollisionFileOf(std::byte{ 2 }), mod);

    const StagedSidecars staged = Stage({ .Collision = Named.Collision, .Probes = {}, .Navigation = Named.Navigation, .Acoustics = {} });
    EXPECT_EQ(staged.CollisionShape, std::vector<std::byte>{ std::byte{ 2 } });
    EXPECT_TRUE(staged.Navigation.has_value());
    EXPECT_EQ(staged.Faults, std::vector<std::string>{});
}

TEST_F(StagedSidecarsTest, OneTheSceneDoesNotNameIsNoFault)
{
    const StagedSidecars staged = Stage({});
    EXPECT_FALSE(staged.CollisionShape.has_value() || staged.Probes.has_value() || staged.Navigation.has_value()
                 || staged.Acoustics.has_value());
    EXPECT_EQ(staged.Faults, std::vector<std::string>{});
}

TEST_F(StagedSidecarsTest, OneThatIsMissingOrBrokenSaysWhichAndWhyAndTheRestStillLoad)
{
    std::vector<std::byte> cutShort = ProbeFileOf({ ProbeVolumeOf(5) });
    cutShort.resize(cutShort.size() / 2);
    Add(*Named.Probes, std::move(cutShort));
    Add(*Named.Navigation, NavigationFileOf("navigation.profile.humanoid"));
    std::vector<std::byte> changed = EncodeAcousticZoneFile(AcousticsOver("surface.stone"));
    changed.back() ^= std::byte{ 1 };
    Add(*Named.Acoustics, std::move(changed));

    const StagedSidecars staged = Stage(Named);
    EXPECT_FALSE(staged.CollisionShape.has_value());
    EXPECT_FALSE(staged.Probes.has_value());
    EXPECT_TRUE(staged.Navigation.has_value());
    EXPECT_FALSE(staged.Acoustics.has_value());
    ASSERT_EQ(staged.Faults.size(), 3u);
    EXPECT_EQ(staged.Faults[0],
              "'asset://levels/hall/collision.scol' was not loaded: no mounted content root has it");
    EXPECT_NE(staged.Faults[1].find("'asset://levels/hall/probes.sprobe' was not loaded: "), std::string::npos)
        << staged.Faults[1];
    EXPECT_NE(staged.Faults[1].find("cut short"), std::string::npos) << staged.Faults[1];
    EXPECT_NE(staged.Faults[2].find("'asset://levels/hall/acoustics.sacoustic' was not loaded: "), std::string::npos)
        << staged.Faults[2];
}

TEST_F(StagedSidecarsTest, AnAssetOfAnotherKindIsRefusedByName)
{
    AssetRef probes = *Named.Probes;
    probes.Type = AssetType::Texture;
    Add(probes, ProbeFileOf({ ProbeVolumeOf(5) }));

    const StagedSidecars staged = Stage({ .Collision = {}, .Probes = Named.Probes, .Navigation = {}, .Acoustics = {} });
    EXPECT_FALSE(staged.Probes.has_value());
    ASSERT_EQ(staged.Faults.size(), 1u);
    EXPECT_NE(staged.Faults[0].find("not a"), std::string::npos) << staged.Faults[0];
}
