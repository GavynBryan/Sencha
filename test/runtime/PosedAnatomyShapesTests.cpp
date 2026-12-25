// Where an anatomy's shapes are, for a pose and a scale (docs/gameplay/anatomy.md).

#include "PosedFigures.h"

#include <anatomy/PosedAnatomyShapes.h>
#include <math/Angle.h>

#include <gtest/gtest.h>

using namespace PosedFigures;

TEST(PosedAnatomyShapes, EveryShapeNamesItsPartWhateverBonesAreMissing)
{
    std::string anatomy(kAnatomy);
    anatomy.replace(anatomy.find(R"("bone": "head")"), 14, R"("bone": "skull")");
    Fixture scene(false, 0, anatomy);
    const AnatomyBinding* bound = scene.Entities.GetResource<AnatomyBindings>().Resolve(
        scene.Data.Find(kAnatomyPath), scene.Skeletons.Find(kSkeleton), scene.Entities);
    ASSERT_NE(bound, nullptr);
    ASSERT_EQ(bound->Shapes.size(), 3u);
    const AnatomyData* parts = scene.Data.TryGet<AnatomyData>(scene.Data.Find(kAnatomyPath), kAnatomyType);
    for (const auto& [shape, name] : { std::pair{ 0, "chest" }, { 1, "leg_l" }, { 2, "leg_r" } })
        EXPECT_EQ(parts->Parts[bound->Shapes[static_cast<std::size_t>(shape)].Part].Name, name);
}

TEST(PosedAnatomyShapes, AnUnevenScaleIsTheEntitysAndNotTheJoints)
{
    SkeletonData skeleton;
    skeleton.Joints.resize(2);
    skeleton.Joints[1].ParentIndex = 0;
    AnatomyBinding anatomy;
    anatomy.Shapes.push_back({ .Shape = CollisionShape::MakeSphere(0.1f), .Joint = 1 });

    // Its X points along the entity's Y, which is twice as long.
    const Transform3f pose[] = { Transform3f::Identity(),
                                 { Vec3d(1.0f, 1.0f, 0.0f), Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(90.0f)),
                                   Vec3d::One() } };
    std::vector<Mat4> joints;
    std::vector<Transform3f> places;
    PlaceAnatomyShapes(anatomy, skeleton, pose, Vec3d(1.0f, 2.0f, 1.0f), joints, places);
    ASSERT_EQ(places.size(), 1u);
    EXPECT_NEAR(places[0].Position.X, 1.0f, 1e-5f);
    EXPECT_NEAR(places[0].Position.Y, 2.0f, 1e-5f);
    EXPECT_NEAR(places[0].Scale.X, 2.0f, 1e-5f);
    EXPECT_NEAR(places[0].Scale.Y, 1.0f, 1e-5f);
    EXPECT_NEAR(places[0].Rotation.Z, std::sin(ToRadians(45.0f)), 1e-5f);
}
