#include <physics/CollisionShapeTriangles.h>

#include <math/geometry/3d/Aabb3d.h>

#include <gtest/gtest.h>

#include <numbers>
#include <vector>

namespace
{
CollisionShape Turned(CollisionShape shape)
{
    shape.Center = { 10.0f, 2.0f, 0.0f };
    shape.Orientation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f);
    return shape;
}
} // namespace

TEST(CollisionShapeTriangles, EachShapeIsClosedFacesOutwardAndKeepsToItsExtent)
{
    const CollisionShape box = CollisionShape::MakeBox({ 1.0f, 2.0f, 3.0f });
    const struct
    {
        const char* What;
        CollisionShape Shape;
        Vec3d Half;
        std::size_t Triangles;
    } cases[] = {
        { "box", box, { 1.0f, 2.0f, 3.0f }, 12 },
        { "turned box", Turned(box), { 3.0f, 2.0f, 1.0f }, 12 },
        { "sphere", CollisionShape::MakeSphere(2.0f), { 2.0f, 2.0f, 2.0f }, 80 },
        { "capsule", CollisionShape::MakeCapsule(0.5f, 1.0f), { 0.5f, 1.5f, 0.5f }, 96 },
    };
    for (const auto& [what, shape, half, triangles] : cases)
    {
        SCOPED_TRACE(what);
        std::vector<Vec3d> corners;
        AppendShapeTriangles(shape, corners);
        ASSERT_EQ(corners.size(), triangles * 3);
        Aabb3d bounds = Aabb3d::Empty();
        Vec3d outward = Vec3d::Zero();
        for (std::size_t i = 0; i < corners.size(); i += 3)
        {
            const Vec3d normal = (corners[i + 1] - corners[i]).Cross(corners[i + 2] - corners[i]);
            EXPECT_GT(normal.Dot(corners[i] - shape.Center), 0.0f) << "triangle " << i / 3;
            outward += normal;
            for (std::size_t corner = i; corner < i + 3; ++corner)
                bounds.ExpandToInclude(corners[corner]);
        }
        EXPECT_NEAR(outward.Magnitude(), 0.0f, 1e-4f) << "a closed surface faces every way alike";
        EXPECT_NEAR(Vec3d::Distance(bounds.HalfExtent(), half), 0.0f, 1e-4f);
        EXPECT_NEAR(Vec3d::Distance(bounds.Center(), shape.Center), 0.0f, 1e-4f);
    }
}

TEST(CollisionShapeTriangles, TheyAreAddedToWhatIsThere)
{
    std::vector<Vec3d> corners{ Vec3d::One() };
    AppendShapeTriangles(Turned(CollisionShape::MakeSphere(1.0f)), corners);
    EXPECT_EQ(corners.size(), 241u);
    EXPECT_EQ(corners.front(), Vec3d::One());
}
