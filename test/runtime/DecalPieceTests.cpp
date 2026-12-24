// A decal cut up to fit the slots of the marks' buffers: neighbours share the corners they have in common, no piece
// is larger than a slot, and one that would take too many pieces is refused whole.

#include <render/DecalClip.h>
#include <render/decal_marks/DecalPieces.h>
#include <render/decal_marks/DecalSlotPool.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace
{
StaticMeshVertex CornerAt(float x, float y)
{
    return { .Position = Vec3d(x, y, 0.0f), .Normal = Vec3d(0, 0, 1) };
}

// Triangles in a row, each with corners of its own though neighbours stand at the same two points.
DecalGeometry Strip(std::uint32_t triangles)
{
    DecalGeometry decal;
    for (std::uint32_t triangle = 0; triangle < triangles; ++triangle)
        for (std::uint32_t corner = triangle; corner < triangle + 3; ++corner)
        {
            decal.Indices.push_back(static_cast<std::uint32_t>(decal.Vertices.size()));
            decal.Vertices.push_back(CornerAt(static_cast<float>(corner / 2), static_cast<float>(corner % 2)));
        }
    return decal;
}

// Triangles that touch nowhere.
DecalGeometry Apart(std::uint32_t triangles)
{
    DecalGeometry decal;
    for (std::uint32_t corner = 0; corner < triangles * 3; ++corner)
    {
        decal.Indices.push_back(corner);
        decal.Vertices.push_back(CornerAt(static_cast<float>(corner), static_cast<float>(corner % 3)));
    }
    return decal;
}

// The triangles as their corners' places, whichever piece holds them.
std::vector<Vec3d> CornersOf(const std::vector<DecalPiece>& pieces)
{
    std::vector<Vec3d> corners;
    for (const DecalPiece& piece : pieces)
        for (const std::uint32_t index : piece.Indices)
            corners.push_back(piece.Vertices.at(index).Position);
    return corners;
}
std::vector<Vec3d> CornersOf(const DecalGeometry& decal)
{
    std::vector<Vec3d> corners;
    for (const std::uint32_t index : decal.Indices)
        corners.push_back(decal.Vertices.at(index).Position);
    return corners;
}
} // namespace

TEST(DecalPieces, NothingIsNoPieces)
{
    const std::optional<std::vector<DecalPiece>> pieces = CutIntoPieces(DecalGeometry{}, 0);
    ASSERT_TRUE(pieces.has_value());
    EXPECT_TRUE(pieces->empty());
}

TEST(DecalPieces, NeighboursShareTheCornersTheyHaveInCommon)
{
    // Thirty triangles of a strip have 32 corners between them, and 90 of their own.
    const DecalGeometry strip = Strip(30);
    const std::optional<std::vector<DecalPiece>> pieces = CutIntoPieces(strip, 4);
    ASSERT_TRUE(pieces.has_value());
    ASSERT_EQ(pieces->size(), 1u);
    EXPECT_EQ(pieces->front().Vertices.size(), kDecalSlotVertices);
    EXPECT_EQ(CornersOf(*pieces), CornersOf(strip));
}

TEST(DecalPieces, ATriangleTooManyForOneSlotStartsTheNext)
{
    const DecalGeometry strip = Strip(31);
    const std::optional<std::vector<DecalPiece>> pieces = CutIntoPieces(strip, 4);
    ASSERT_TRUE(pieces.has_value());
    ASSERT_EQ(pieces->size(), 2u);
    EXPECT_EQ(pieces->back().Vertices.size(), 3u) << "its indices count from its own first corner";
    EXPECT_EQ(CornersOf(*pieces), CornersOf(strip));
}

TEST(DecalPieces, IndicesFillASlotWhenCornersDoNot)
{
    DecalGeometry fan;
    for (std::uint32_t triangle = 0; triangle < 33; ++triangle)
        for (const std::uint32_t corner : { 0u, 1u, 2u })
        {
            fan.Indices.push_back(static_cast<std::uint32_t>(fan.Vertices.size()));
            fan.Vertices.push_back(CornerAt(static_cast<float>(corner), static_cast<float>(corner == 1)));
        }
    const std::optional<std::vector<DecalPiece>> pieces = CutIntoPieces(fan, 4);
    ASSERT_TRUE(pieces.has_value());
    ASSERT_EQ(pieces->size(), 2u);
    EXPECT_EQ(pieces->front().Indices.size(), kDecalSlotIndices);
    EXPECT_EQ(pieces->back().Indices.size(), 3u);
}

TEST(DecalPieces, OnePieceTooManyRefusesItAll)
{
    // Ten triangles that touch nowhere fill a slot.
    EXPECT_EQ(CutIntoPieces(Apart(40), 4)->size(), 4u);
    EXPECT_FALSE(CutIntoPieces(Apart(41), 4).has_value());
    EXPECT_FALSE(CutIntoPieces(Apart(1), 0).has_value());
}

TEST(DecalPieces, EachKnowsItsOwnBounds)
{
    const std::optional<std::vector<DecalPiece>> pieces = CutIntoPieces(Apart(20), 4);
    ASSERT_EQ(pieces->size(), 2u);
    EXPECT_EQ(pieces->front().Bounds.Min.X, 0.0f);
    EXPECT_EQ(pieces->front().Bounds.Max.X, 29.0f);
    EXPECT_EQ(pieces->back().Bounds.Min.X, 30.0f);
    EXPECT_EQ(pieces->back().Bounds.Max.X, 59.0f);
}
