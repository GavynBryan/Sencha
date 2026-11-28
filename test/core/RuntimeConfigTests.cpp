#include <gtest/gtest.h>

#include <core/config/RuntimeConfig.h>
#include <core/json/JsonParser.h>

#include <optional>
#include <string_view>

namespace
{
    std::optional<EngineRuntimeConfig> Parse(std::string_view json,
                                             RuntimeConfigError* error = nullptr)
    {
        auto root = JsonParse(json);
        if (!root)
        {
            ADD_FAILURE() << "test JSON failed to parse: " << json;
            return std::nullopt;
        }
        return DeserializeRuntimeConfig(*root, error);
    }
}

TEST(RuntimeConfig, EmptyObjectYieldsDefaults)
{
    auto config = Parse("{}");
    ASSERT_TRUE(config.has_value());
    EXPECT_DOUBLE_EQ(config->FixedTickRate, 60.0);
    EXPECT_DOUBLE_EQ(config->TargetFps, 0.0);
    EXPECT_DOUBLE_EQ(config->ResizeSettleSeconds, 0.10);
    EXPECT_DOUBLE_EQ(config->AsyncCommitBudgetMs, 2.0);
    EXPECT_EQ(config->MaxFixedTicksPerFrame, 4);
    EXPECT_DOUBLE_EQ(config->MaxFrameWallDeltaSeconds, 0.25);
    EXPECT_EQ(config->JobWorkerCount, -1);
    EXPECT_EQ(config->AsyncTaskThreadCount, 1);
}

TEST(RuntimeConfig, ReadsCatchUpBoundsInEitherSpelling)
{
    auto camel = Parse(R"({
        "maxFixedTicksPerFrame": 8,
        "maxFrameWallDeltaSeconds": 0.5
    })");
    ASSERT_TRUE(camel.has_value());
    EXPECT_EQ(camel->MaxFixedTicksPerFrame, 8);
    EXPECT_DOUBLE_EQ(camel->MaxFrameWallDeltaSeconds, 0.5);

    auto snake = Parse(R"({
        "max_fixed_ticks_per_frame": 2,
        "max_frame_wall_delta_seconds": 0.1
    })");
    ASSERT_TRUE(snake.has_value());
    EXPECT_EQ(snake->MaxFixedTicksPerFrame, 2);
    EXPECT_DOUBLE_EQ(snake->MaxFrameWallDeltaSeconds, 0.1);
}

TEST(RuntimeConfig, RejectsCatchUpBoundsThatWouldStallSimulation)
{
    RuntimeConfigError error;
    // Zero ticks per frame would emit no simulation at all.
    EXPECT_FALSE(Parse(R"({"maxFixedTicksPerFrame": 0})", &error).has_value());
    EXPECT_NE(error.Message.find("maxFixedTicksPerFrame"), std::string::npos);

    EXPECT_FALSE(Parse(R"({"maxFrameWallDeltaSeconds": 0.0})", &error).has_value());
    EXPECT_NE(error.Message.find("maxFrameWallDeltaSeconds"), std::string::npos);
}

TEST(RuntimeConfig, ReadsCamelCaseFields)
{
    auto config = Parse(R"({
        "fixedTickRate": 120.0,
        "asyncCommitBudgetMs": 0.0,
        "jobWorkerCount": 4,
        "asyncTaskThreadCount": 3
    })");
    ASSERT_TRUE(config.has_value());
    EXPECT_DOUBLE_EQ(config->FixedTickRate, 120.0);
    EXPECT_DOUBLE_EQ(config->AsyncCommitBudgetMs, 0.0);
    EXPECT_EQ(config->JobWorkerCount, 4);
    EXPECT_EQ(config->AsyncTaskThreadCount, 3);
}

TEST(RuntimeConfig, ReadsSnakeCaseFields)
{
    auto config = Parse(R"({
        "job_worker_count": 0,
        "async_task_thread_count": 2,
        "async_commit_budget_ms": 5.5
    })");
    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config->JobWorkerCount, 0);
    EXPECT_EQ(config->AsyncTaskThreadCount, 2);
    EXPECT_DOUBLE_EQ(config->AsyncCommitBudgetMs, 5.5);
}

TEST(RuntimeConfig, RejectsNonObjectRoot)
{
    auto root = JsonParse("[1, 2, 3]");
    ASSERT_TRUE(root.has_value());
    RuntimeConfigError error;
    EXPECT_FALSE(DeserializeRuntimeConfig(*root, &error).has_value());
    EXPECT_FALSE(error.Message.empty());
}

TEST(RuntimeConfig, RejectsNonPositiveTickRate)
{
    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"fixedTickRate": 0.0})", &error).has_value());
    EXPECT_NE(error.Message.find("fixedTickRate"), std::string::npos);
}

TEST(RuntimeConfig, RejectsNegativeCommitBudget)
{
    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"asyncCommitBudgetMs": -1.0})", &error).has_value());
    EXPECT_NE(error.Message.find("asyncCommitBudgetMs"), std::string::npos);
}

TEST(RuntimeConfig, RejectsJobWorkerCountBelowAuto)
{
    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"jobWorkerCount": -2})", &error).has_value());
    EXPECT_NE(error.Message.find("jobWorkerCount"), std::string::npos);
}

TEST(RuntimeConfig, RejectsFractionalIntegerFields)
{
    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"jobWorkerCount": 1.5})", &error).has_value());
    EXPECT_NE(error.Message.find("integer"), std::string::npos);
}

TEST(RuntimeConfig, RejectsZeroAsyncTaskThreads)
{
    // The engine never pumps async work inline; zero task threads would
    // strand every zone load, so the floor is 1.
    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"asyncTaskThreadCount": 0})", &error).has_value());
    EXPECT_NE(error.Message.find("asyncTaskThreadCount"), std::string::npos);
}

TEST(RuntimeConfig, RejectsWrongFieldTypes)
{
    EXPECT_FALSE(Parse(R"({"fixedTickRate": "fast"})").has_value());
    EXPECT_FALSE(Parse(R"({"hasLocalPlayer": 1})").has_value());
}

TEST(RuntimeConfig, StreamingFieldsParseAndDefault)
{
    const auto defaults = Parse(R"({})");
    ASSERT_TRUE(defaults.has_value());
    EXPECT_EQ(defaults->StreamingHopCount, 1);
    EXPECT_DOUBLE_EQ(defaults->StreamingLingerSeconds, 3.0);
    EXPECT_EQ(defaults->StreamingResidentZoneCap, 8);

    const auto parsed = Parse(R"({
        "streaming_hop_count": 2,
        "streaming_linger_seconds": 0.5,
        "streaming_resident_zone_cap": 4
    })");
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->StreamingHopCount, 2);
    EXPECT_DOUBLE_EQ(parsed->StreamingLingerSeconds, 0.5);
    EXPECT_EQ(parsed->StreamingResidentZoneCap, 4);
}

TEST(RuntimeConfig, StreamingFieldsRejectInvalid)
{
    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"streaming_hop_count": -1})", &error).has_value());
    EXPECT_NE(error.Message.find("streamingHopCount"), std::string::npos);

    EXPECT_FALSE(Parse(R"({"streaming_linger_seconds": -0.1})", &error).has_value());
    EXPECT_NE(error.Message.find("streamingLingerSeconds"), std::string::npos);

    // Non-finite literals never survive the JSON parser; the isfinite clause
    // guards programmatic construction only.
    EXPECT_FALSE(Parse(R"({"streaming_resident_zone_cap": 0})", &error).has_value());
    EXPECT_NE(error.Message.find("streamingResidentZoneCap"), std::string::npos);
}

TEST(RuntimeConfig, StreamingPreloadFieldsParseAndValidate)
{
    const auto defaults = Parse(R"({})");
    ASSERT_TRUE(defaults.has_value());
    EXPECT_TRUE(defaults->StreamingNeighborVisible);
    EXPECT_TRUE(defaults->StreamingNeighborPhysics);
    EXPECT_EQ(defaults->StreamingNeighborLogicHops, 1);
    EXPECT_DOUBLE_EQ(defaults->StreamingRadius, 0.0);

    const auto parsed = Parse(R"({
        "streaming_neighbor_visible": false,
        "streaming_neighbor_physics": false,
        "streaming_neighbor_logic_hops": 0,
        "streaming_radius": 64.0
    })");
    ASSERT_TRUE(parsed.has_value());
    EXPECT_FALSE(parsed->StreamingNeighborVisible);
    EXPECT_FALSE(parsed->StreamingNeighborPhysics);
    EXPECT_EQ(parsed->StreamingNeighborLogicHops, 0);
    EXPECT_DOUBLE_EQ(parsed->StreamingRadius, 64.0);

    const auto camel = Parse(R"({"streamingNeighborLogicHops": 2})");
    ASSERT_TRUE(camel.has_value());
    EXPECT_EQ(camel->StreamingNeighborLogicHops, 2);

    RuntimeConfigError error;
    EXPECT_FALSE(Parse(R"({"streaming_radius": -1.0})", &error).has_value());
    EXPECT_NE(error.Message.find("streamingRadius"), std::string::npos);
    EXPECT_FALSE(Parse(R"({"streaming_neighbor_logic_hops": -1})", &error).has_value());
    EXPECT_NE(error.Message.find("streamingNeighborLogicHops"), std::string::npos);
}

TEST(RuntimeConfig, ReadsContentRootsInEitherSpelling)
{
    auto camel = Parse(R"({"contentRoots": ["assets", "../shared"]})");
    ASSERT_TRUE(camel.has_value());
    ASSERT_EQ(camel->ContentRoots.size(), 2u);
    EXPECT_EQ(camel->ContentRoots[0], "assets");
    EXPECT_EQ(camel->ContentRoots[1], "../shared");

    auto snake = Parse(R"({"content_roots": ["content"]})");
    ASSERT_TRUE(snake.has_value());
    ASSERT_EQ(snake->ContentRoots.size(), 1u);
    EXPECT_EQ(snake->ContentRoots[0], "content");

    // Absent keeps the default, which is the one root beside the working directory.
    auto absent = Parse("{}");
    ASSERT_TRUE(absent.has_value());
    ASSERT_EQ(absent->ContentRoots.size(), 1u);
    EXPECT_EQ(absent->ContentRoots[0], "assets");
}

TEST(RuntimeConfig, RejectsContentRootsThatAreNotStrings)
{
    EXPECT_FALSE(Parse(R"({"contentRoots": "assets"})").has_value());
    EXPECT_FALSE(Parse(R"({"contentRoots": ["assets", 3]})").has_value());
}
