// A decal.mark asset is read with what it leaves out filled in, and the same seed makes the same mark of it anywhere.

#include <assets/data/DataAssetCache.h>
#include <assets/data/DataType.h>
#include <core/json/JsonParser.h>
#include <render/MaterialCache.h>
#include <render/decal_marks/DecalMarkDefinition.h>
#include <render/decal_marks/DecalMarks.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <format>
#include <memory>
#include <set>
#include <string>
#include <utility>

namespace
{
std::string ErrorReading(const std::string& json, DecalMarkDefinition& mark)
{
    std::string error;
    const std::optional<JsonValue> data = JsonParse(json);
    EXPECT_TRUE(data.has_value());
    (void)ReadDataType(*data, mark, error);
    return error;
}

DecalMarkDefinition Splat()
{
    DecalMarkDefinition mark;
    mark.Columns = 4;
    mark.Rows = 2;
    mark.SmallestSize = 0.2f;
    mark.LargestSize = 0.6f;
    mark.Depth = 0.3f;
    return mark;
}

Vec3d TopOf(const DecalBox& box) { return box.Rotation.RotateVector(Vec3d(0, 1, 0)); }
Vec3d FrontOf(const DecalBox& box) { return box.Rotation.RotateVector(Vec3d(0, 0, 1)); }
} // namespace

TEST(DecalMarkDefinition, NeedsOnlyAMaterial)
{
    DecalMarkDefinition mark;
    EXPECT_EQ(ErrorReading(R"({ "material": "asset://hole.smat" })", mark), "");
    EXPECT_EQ(mark.Material, "asset://hole.smat");
    EXPECT_EQ(mark.Columns * mark.Rows, 1);
    EXPECT_NE(ErrorReading("{}", mark), "");
}

TEST(DecalMarkDefinition, RefusesWhatCannotBeDrawn)
{
    DecalMarkDefinition mark;
    EXPECT_NE(ErrorReading(R"({ "material": "a", "smallest": 0.5, "largest": 0.2 })", mark), "");
    EXPECT_NE(ErrorReading(R"({ "material": "a", "columns": 0 })", mark), "");
    EXPECT_NE(ErrorReading(R"({ "material": "a", "depth": 0 })", mark), "");
}

TEST(DecalMarkDefinition, TheSameSeedMakesTheSameMark)
{
    const DecalMarkPlace place{ .Point = Vec3d(1, 2, 3), .Normal = Vec3d(0, 0, 1), .Target = {}, .Seed = 77 };
    EXPECT_EQ(DecalBoxOfMark(Splat(), place), DecalBoxOfMark(Splat(), place));
    DecalMarkPlace other = place;
    other.Seed = 78;
    EXPECT_NE(DecalBoxOfMark(Splat(), place), DecalBoxOfMark(Splat(), other));
}

TEST(DecalMarkDefinition, SeedsUseEveryPictureAndStayWithinTheSizes)
{
    std::set<std::pair<float, float>> pictures;
    for (std::uint64_t seed = 0; seed < 400; ++seed)
    {
        const DecalBox box = DecalBoxOfMark(Splat(), { .Point = {}, .Normal = Vec3d(0, 0, 1), .Target = {}, .Seed = seed,
                                                       .Scale = 2.0f });
        EXPECT_GE(box.Size.X, 0.4f);
        EXPECT_LE(box.Size.X, 1.2f);
        EXPECT_EQ(box.Size.X, box.Size.Y);
        EXPECT_EQ(box.Size.Z, 0.3f) << "scale does not reach deeper";
        EXPECT_EQ(box.Picture.Size, Vec2d(0.25f, 0.5f));
        pictures.insert({ box.Picture.Position.X, box.Picture.Position.Y });
    }
    EXPECT_EQ(pictures.size(), 8u);
}

TEST(DecalMarkDefinition, WithoutRollThePictureStandsUpright)
{
    DecalMarkDefinition mark = Splat();
    mark.RollDegrees = 0.0f;
    for (const Vec3d& normal : { Vec3d(0, 0, 1), Vec3d(1, 0, 0), Vec3d(-1, 0, 1).Normalized() })
    {
        const DecalBox box = DecalBoxOfMark(mark, { .Point = {}, .Normal = normal, .Target = {}, .Seed = 5 });
        EXPECT_NEAR((FrontOf(box) - normal).Magnitude(), 0.0f, 1.0e-5f);
        EXPECT_NEAR((TopOf(box) - Vec3d::Up()).Magnitude(), 0.0f, 1.0e-5f);
    }
    const DecalBox floor = DecalBoxOfMark(mark, { .Point = {}, .Normal = Vec3d::Up(), .Target = {}, .Seed = 5 });
    EXPECT_NEAR((FrontOf(floor) - Vec3d::Up()).Magnitude(), 0.0f, 1.0e-5f);
}

TEST(DecalMarkDefinition, RollStaysWithinWhatIsAllowed)
{
    DecalMarkDefinition mark = Splat();
    mark.RollDegrees = 15.0f;
    float farthest = 0.0f;
    for (std::uint64_t seed = 0; seed < 200; ++seed)
        farthest = std::max(farthest, std::acos(TopOf(DecalBoxOfMark(mark, { .Point = {}, .Normal = Vec3d(0, 0, 1),
                                                                             .Target = {}, .Seed = seed }))
                                                    .Y));
    EXPECT_LE(farthest, ToRadians(15.01f));
    EXPECT_GT(farthest, ToRadians(13.0f));
}

TEST(DecalMarkDefinition, OnlyADecalMaterialIsLeft)
{
    MaterialCache materials;
    Material decal;
    decal.AlphaMode = MaterialAlphaMode::Decal;
    (void)materials.Register("asset://hole.smat", decal);
    (void)materials.Register("asset://brick.smat", Material{});
    DataAssetCache definitions;
    for (const char* name : { "hole", "brick", "not_loaded" })
    {
        DecalMarkDefinition mark;
        mark.Material = std::format("asset://{}.smat", name);
        (void)definitions.Register(std::format("asset://{}.sdata", name), std::string(kDecalMarkType),
                                   std::make_shared<const DecalMarkDefinition>(mark));
    }
    DecalMarks marks(2);
    const auto leave = [&](const char* path) {
        return LeaveDecalMark(marks, materials, definitions, path, { .Point = {}, .Normal = Vec3d::Up(), .Target = {} });
    };
    EXPECT_EQ(leave("asset://brick.sdata"), DecalMarkAnswer::NotADecalMaterial);
    EXPECT_EQ(leave("asset://not_loaded.sdata"), DecalMarkAnswer::NotADecalMaterial);
    EXPECT_EQ(leave("asset://no_such_mark.sdata"), DecalMarkAnswer::NotAMark);
    for (std::size_t left = 0; left < kMostWaitingMarks; ++left)
        ASSERT_EQ(leave("asset://hole.sdata"), DecalMarkAnswer::Queued);
    EXPECT_EQ(leave("asset://hole.sdata"), DecalMarkAnswer::TooManyWaiting);
}
