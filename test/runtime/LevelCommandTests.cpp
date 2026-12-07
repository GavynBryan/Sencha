#include <app/LevelCommands.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
std::optional<LevelChangeRequest> Travel(std::vector<std::string> args, std::string* problem = nullptr)
{
    std::string said;
    std::optional<LevelChangeRequest> request = WorldTravelFor(args, said);
    if (problem != nullptr)
        *problem = said;
    return request;
}
} // namespace

// The start zone rides the request, because the load is queued: a command that
// follows it runs before any world exists.
TEST(WorldCommand, AStartZoneTravelsWithTheWorldItNames)
{
    const std::optional<LevelChangeRequest> request = Travel({ "castle", "c6222e8e52cc5099" });
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(request->Level(), (LevelReference{ .Kind = LevelKind::World, .Name = "castle" }));
    ASSERT_TRUE(request->Focus().has_value());
    EXPECT_EQ(request->Focus()->Value, 0xc6222e8e52cc5099ull);
}

TEST(WorldCommand, AWorldAloneStartsWhereItsManifestSays)
{
    const std::optional<LevelChangeRequest> request = Travel({ "castle" });
    ASSERT_TRUE(request.has_value());
    EXPECT_FALSE(request->Focus().has_value());
}

TEST(WorldCommand, MalformedArgumentsAreRefusedWithTheReason)
{
    std::string problem;
    EXPECT_FALSE(Travel({}, &problem).has_value());
    EXPECT_NE(problem.find("usage"), std::string::npos);
    EXPECT_FALSE(Travel({ "castle", "not-a-zone" }, &problem).has_value());
    EXPECT_NE(problem.find("not-a-zone"), std::string::npos);
    EXPECT_FALSE(Travel({ "castle", "c6222e8e52cc5099", "extra" }, &problem).has_value());
}
