// What a mark lands on: the thing struck and what is attached to it, wherever on it the point struck lies nearest,
// or without one, everything at the point that physics does not move.

#include "DecalMarkScene.h"
#include "PosedCharacterScene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
std::vector<EntityId> StillThingsAt(const DecalMarkScene& scene, const Vec3d& point)
{
    const DecalBox box{ .Center = point, .Size = Vec3d(0.1f, 0.1f, 0.1f) };
    StillMeshSearch search;
    std::vector<StillMesh> found;
    search.Find(scene.Around(), { &box, 1 }, found);
    std::vector<EntityId> entities;
    for (const StillMesh& mesh : found)
        entities.push_back(mesh.Receiver.Entity);
    return entities;
}

std::vector<EntityId> ReceiversOf(const MeshesOfTarget& meshes)
{
    std::vector<EntityId> entities;
    for (const MarkReceiver& receiver : meshes.Receivers)
        entities.push_back(receiver.Entity);
    return entities;
}

const Vec3d kOnTheWall(0.0f, 0.0f, 0.0f);
} // namespace

TEST(StillMeshSearch, FindsWhatReachesTheBoxAndNothingElse)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d::One())), Vec3d(0.0f, 0.0f, 3.0f));
    EXPECT_EQ(StillThingsAt(scene, kOnTheWall), std::vector{ wall });
    EXPECT_TRUE(StillThingsAt(scene, Vec3d(0.0f, 0.0f, 1.0f)).empty());
}

TEST(StillMeshSearch, OneWalkServesEveryBox)
{
    DecalMarkScene scene;
    const StaticMeshHandle slab = scene.AddMesh(DecalMarkScene::Slab(Vec3d::One()));
    const EntityId left = scene.Place(slab, Vec3d(-5.0f, 0.0f, 0.0f));
    scene.Place(slab, Vec3d::Zero()); // between the two boxes, and in neither
    const EntityId right = scene.Place(slab, Vec3d(5.0f, 0.0f, 0.0f));
    const std::vector<DecalBox> boxes{ { .Center = Vec3d(-5.0f, 0.0f, 0.5f), .Size = Vec3d(0.1f, 0.1f, 0.1f) },
                                       { .Center = Vec3d(5.0f, 0.0f, 0.5f), .Size = Vec3d(0.1f, 0.1f, 0.1f) } };
    StillMeshSearch search;
    std::vector<StillMesh> found;
    search.Find(scene.Around(), boxes, found);
    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(found[0].Receiver.Entity, left);
    EXPECT_EQ(found[1].Receiver.Entity, right);
}

TEST(StillMeshSearch, LeavesOutWhatPhysicsMoves)
{
    DecalMarkScene scene;
    const EntityId crate = scene.PlaceWall();
    ASSERT_FALSE(StillThingsAt(scene, kOnTheWall).empty());
    scene.MakeMovable(crate);
    EXPECT_TRUE(StillThingsAt(scene, kOnTheWall).empty());
}

TEST(StillMeshSearch, LeavesOutSectionsHiddenAndMaterialsThatTakeNoDecals)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    StaticMeshComponent& drawn = *scene.Entities.TryGet<StaticMeshComponent>(wall);

    drawn.SectionMask = 0;
    EXPECT_TRUE(StillThingsAt(scene, kOnTheWall).empty());
    drawn.SectionMask = 1;
    EXPECT_FALSE(StillThingsAt(scene, kOnTheWall).empty());

    Material glass;
    glass.AlphaMode = MaterialAlphaMode::Blend;
    drawn.Materials = scene.MaterialSets.Acquire(std::array{ scene.Materials.Create(glass) });
    EXPECT_TRUE(StillThingsAt(scene, kOnTheWall).empty());
}

TEST(MarkTarget, IsTheThingStruckAndWhatIsAttachedToIt)
{
    DecalMarkScene scene;
    const StaticMeshHandle box = scene.AddMesh(DecalMarkScene::Slab(Vec3d::One()));
    const EntityId cart = scene.Place(box, Vec3d::Zero());
    const EntityId wheel = scene.Place(box, Vec3d(1.0f, 0.0f, 0.0f));
    scene.Entities.AddComponent(wheel, Parent{ cart });
    const EntityId driver = scene.Place(box, Vec3d(2.0f, 0.0f, 0.0f));
    PropagateTransforms(scene.Entities);

    const MeshesOfTarget ofCart = FindMeshesOfTarget(scene.Around(), cart, Vec3d::Zero());
    EXPECT_TRUE(ofCart.OnlyThese);
    EXPECT_EQ(ReceiversOf(ofCart), (std::vector{ cart, wheel }));
    EXPECT_EQ(ReceiversOf(FindMeshesOfTarget(scene.Around(), wheel, Vec3d::Zero())), std::vector{ wheel })
        << "what it is attached to was not struck";
    EXPECT_EQ(ReceiversOf(FindMeshesOfTarget(scene.Around(), driver, Vec3d::Zero())), std::vector{ driver });
}

TEST(MarkTarget, WithNoMeshSaysSo)
{
    DecalMarkScene scene;
    const EntityId trigger = scene.PlaceNothing(Vec3d::Zero());
    EXPECT_FALSE(FindMeshesOfTarget(scene.Around(), trigger, Vec3d::Zero()).OnlyThese);
    EXPECT_FALSE(FindMeshesOfTarget(scene.Around(), EntityId{}, Vec3d::Zero()).OnlyThese);
}

TEST(MarkTarget, ACharacterStruckInTheBodyTakesNothingAndItsShieldStillDoes)
{
    DecalMarkScene scene;
    const EntityId body = scene.PlaceNothing(Vec3d::Zero());
    GpuStaticMesh skin;
    skin.LocalBounds = Aabb3d(Vec3d(-0.3f, -1.0f, -0.3f), Vec3d(0.3f, 1.0f, 0.3f));
    MeshSkinning skinning;
    skinning.JointCount = 1;
    SkinnedMeshComponent skinned;
    skinned.Mesh = scene.SkinnedMeshes.Adopt("asset://body.smesh", skin, BufferHandle{}, skinning, {});
    skinned.Materials = scene.PlainPaint;
    scene.Entities.AddComponent(body, skinned);
    const EntityId shield =
        scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d(0.8f, 0.8f, 0.1f))), Vec3d(0.0f, 0.0f, 0.6f));
    scene.Entities.AddComponent(shield, Parent{ body });
    LocalTransform held{};
    held.Value.Position = Vec3d(0.0f, 0.0f, 0.6f);
    *scene.Entities.TryGet<LocalTransform>(shield) = held;
    PropagateTransforms(scene.Entities);

    const MeshesOfTarget chest = FindMeshesOfTarget(scene.Around(), body, Vec3d(0.0f, 0.5f, 0.3f));
    EXPECT_TRUE(chest.OnlyThese) << "so the mark does not fall on the wall behind instead";
    EXPECT_TRUE(chest.Receivers.empty());
    EXPECT_EQ(ReceiversOf(FindMeshesOfTarget(scene.Around(), body, Vec3d(0.0f, 0.0f, 0.65f))), std::vector{ shield });
}

TEST(MarkTarget, AHandReachedOutOfTheRestBoxIsTheCharacter)
{
    SkinnedBody body;
    body.AddJoint(-1, Vec3d(0.0f, 1.0f, 0.0f));
    for (const float side : { -0.2f, 0.2f })
        body.AddVertex(Vec3d(side, side + 1.0f, side), { .Joints = { 0 }, .Weights = { 255 } });
    const std::vector<Transform3f> atRest = body.BindPose();
    std::vector<Transform3f> reaching = atRest;
    reaching[0].Position.X = 2.0f;

    PosedCharacterScene scene(body);
    const EntityId character = scene.Character(Vec3d::Zero(), atRest, reaching);
    const MeshGeometry slab = DecalMarkScene::Slab(Vec3d::One());
    StaticMeshComponent carried;
    carried.Mesh = scene.Meshes.Adopt("asset://carried.smesh", DecalMarkScene::Resident(slab), MeshTriangles(slab));
    carried.Materials = scene.Mesh.Materials;
    scene.Entities.AddComponent(character, carried);
    const auto struckAt = [&](float x) {
        const MarkSurroundings around{ .Entities = scene.Entities,
                                       .Meshes = scene.Meshes,
                                       .Materials = scene.Materials,
                                       .MaterialSets = scene.MaterialSets,
                                       .SkinnedMeshes = &scene.SkinnedMeshes,
                                       .Skeletons = &scene.Skeletons };
        return ReceiversOf(FindMeshesOfTarget(around, character, Vec3d(x, 1.0f, 0.0f)));
    };
    EXPECT_TRUE(struckAt(2.0f).empty()) << "where its pose is";
    EXPECT_EQ(struckAt(0.0f), std::vector{ character }) << "where it was at rest";
}

TEST(MarkTarget, TheBoxMovesToWhereTheTargetHasGone)
{
    DecalMarkScene scene;
    const EntityId crate = scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d::One())), Vec3d(0.4f, 0.0f, -0.7f));
    const std::vector<MarkReceiver> receivers = FindMeshesOfTarget(scene.Around(), crate, Vec3d::Zero()).Receivers;

    // Struck where its front was, a step ago.
    const DecalBox struck{ .Center = Vec3d::Zero(), .Size = Vec3d(0.1f, 0.1f, 0.1f) };
    const std::optional<BoxOnTarget> moved = MoveBoxOntoTarget(scene.Around(), struck, receivers);
    ASSERT_TRUE(moved.has_value());
    EXPECT_NEAR((moved->Box.Center - Vec3d(0.0f, 0.0f, -0.2f)).Magnitude(), 0.0f, 1.0e-5f);
    EXPECT_EQ(moved->Box.Rotation, struck.Rotation);
}

TEST(MarkTarget, NothingTakesAMarkAMetreAway)
{
    DecalMarkScene scene;
    const StaticMeshHandle box = scene.AddMesh(DecalMarkScene::Slab(Vec3d::One()));
    const DecalBox struck{ .Center = Vec3d::Zero(), .Size = Vec3d(0.1f, 0.1f, 0.1f) };
    const auto moved = [&](float behind) {
        const EntityId crate = scene.Place(box, Vec3d(0.0f, 0.0f, -0.5f - behind));
        return MoveBoxOntoTarget(scene.Around(), struck,
                                 FindMeshesOfTarget(scene.Around(), crate, Vec3d::Zero()).Receivers);
    };
    EXPECT_TRUE(moved(kFarthestMarkFromTarget - 0.001f).has_value());
    EXPECT_FALSE(moved(kFarthestMarkFromTarget + 0.001f).has_value());
}
