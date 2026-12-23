#include "LevelWithMeshesFixture.h"

#include "document/CookSourceFiles.h"
#include "document/DocumentCook.h"
#include "document/EditorScene.h"

#include <gtest/gtest.h>

using PlacedMeshLightBakeTest = LevelWithMeshesTest;

TEST_F(PlacedMeshLightBakeTest, AMeshParentedToSomethingBlocksLightWhereItStands)
{
    WriteMesh("meshes/panel.smesh", TriangleDrawnBySections(1));
    const EntityId shelf = Document.GetScene().CreateEntity(Transform3f::Translation({ 10, 0, 0 }), "Shelf");
    const EntityId panel = PlaceMesh(Transform3f::Translation({ 0, 2, 0 }), "asset://meshes/panel.smesh", { kPlain });
    ASSERT_TRUE(Document.GetScene().SetParent(panel, shelf));
    Document.GetScene().RefreshDerivedTransforms();

    CookSourceFiles files(Root, Logging);
    const Aabb3d bounds = CollectBakeHalo(Document, files, &Assets).Bounds;
    EXPECT_NEAR(bounds.Min.X, 10.0f, 1e-4f);
    EXPECT_NEAR(bounds.Min.Y, 2.0f, 1e-4f);
}
