// What a bake reads of a level: lights and probe volumes where they stand in the world, in an order that editing
// does not change, and mesh files only when something needs them.

#include "LevelWithMeshesFixture.h"

#include "document/CookSourceFiles.h"
#include "document/DocumentCook.h"
#include "document/DocumentCookSnapshot.h"
#include "document/EditorScene.h"

#include <math/Quat.h>
#include <physics/components/RigidBody.h>
#include <render/IrradianceVolumeComponent.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>

#include <gtest/gtest.h>

#include <numbers>
#include <optional>

namespace
{
class BakeInputTest : public LevelWithMeshesTest
{
protected:
    // Hangs `component` two metres above a holder ten metres along X, turned a quarter turn to the left.
    template <typename Component>
    void Hang(const Component& component)
    {
        EditorScene& scene = Document.GetScene();
        const Quatf quarterTurn = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> / 2.0f);
        const EntityId holder =
            scene.CreateEntity(Transform3f{ Vec3d(10, 0, 0), quarterTurn, Vec3d::One() }, "Holder");
        const EntityId entity = scene.CreateEntity(Transform3f::Translation({ 0, 2, 0 }), "Hung");
        scene.GetRegistry().Components.AddComponent(entity, component);
        ASSERT_TRUE(scene.SetParent(entity, holder));
        scene.RefreshDerivedTransforms();
    }

    DocumentCookInput Collect()
    {
        CookSourceFiles files(Root, Logging);
        std::optional<DocumentCookInput> input = CollectDocumentCookInput(Document, files, 16.0, Logging, &Assets);
        EXPECT_TRUE(input.has_value());
        return std::move(*input);
    }

    static void ExpectAt(const Vec3d& actual, const Vec3d& expected)
    {
        EXPECT_NEAR(actual.X, expected.X, 1e-4f);
        EXPECT_NEAR(actual.Y, expected.Y, 1e-4f);
        EXPECT_NEAR(actual.Z, expected.Z, 1e-4f);
    }
};
}

TEST_F(BakeInputTest, APointLightIsBakedWhereItStands)
{
    Hang(PointLightComponent{ .BakeContribution = LightBakeContribution::Direct });
    const DocumentCookInput input = Collect();
    ASSERT_EQ(input.Snapshot().BakeLights.size(), 1u);
    ExpectAt(input.Snapshot().BakeLights[0].Position, { 10, 2, 0 });
}

TEST_F(BakeInputTest, ASpotLightIsBakedWhereItStandsAndPointsAsItDoes)
{
    Hang(SpotLightComponent{ .BakeContribution = LightBakeContribution::Direct });
    const DocumentCookInput input = Collect();
    ASSERT_EQ(input.Snapshot().BakeLights.size(), 1u);
    ExpectAt(input.Snapshot().BakeLights[0].Position, { 10, 2, 0 });
    ExpectAt(input.Snapshot().BakeLights[0].Direction, { -1, 0, 0 });
}

// The probe lattice is along the world's axes: a turn, its own or a holder's, does not turn it.
TEST_F(BakeInputTest, AProbeVolumeIsBakedAboutWhereItStands)
{
    Hang(IrradianceVolumeComponent{ .HalfExtents = Vec3d(2, 1, 3) });
    const DocumentCookInput input = Collect();
    ASSERT_EQ(input.Snapshot().ProbeVolumes.size(), 1u);
    const Aabb3d bounds = input.Snapshot().ProbeVolumes[0].Grid.Bounds();
    ExpectAt(bounds.Min, { 8, 1, -3 });
    ExpectAt(bounds.Max, { 12, 3, 3 });
}

TEST_F(BakeInputTest, AddingAndRemovingAComponentDoesNotReorderLights)
{
    EditorScene& scene = Document.GetScene();
    World& world = scene.GetRegistry().Components;
    const auto addLight = [&](float x) {
        const EntityId light = scene.CreateEntity(Transform3f::Translation({ x, 0, 0 }), "Light");
        world.AddComponent(light, PointLightComponent{ .BakeContribution = LightBakeContribution::Direct });
        return light;
    };
    const EntityId first = addLight(1);
    addLight(2);
    scene.RefreshDerivedTransforms();
    world.AddComponent(first, RigidBody{});
    world.RemoveComponent<RigidBody>(first);
    scene.RefreshDerivedTransforms();

    const DocumentCookInput input = Collect();
    ASSERT_EQ(input.Snapshot().BakeLights.size(), 2u);
    ExpectAt(input.Snapshot().BakeLights[0].Position, { 1, 0, 0 });
}

TEST_F(BakeInputTest, MeshesAreReadOnlyForLightOrDecals)
{
    WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
    PlaceMesh(Transform3f::Identity(), "asset://meshes/panel.smesh", { kPlain });
    std::filesystem::remove(Root / "meshes/panel.smesh");
    (void)Collect();
    EXPECT_EQ(Log->Count("could not read mesh"), 0u);
    Hang(PointLightComponent{ .BakeContribution = LightBakeContribution::Direct });
    (void)Collect();
    EXPECT_EQ(Log->Count("could not read mesh"), 1u);
}
