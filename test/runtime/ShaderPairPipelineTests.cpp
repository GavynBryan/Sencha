#include "CapturedLog.h"

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/ShaderPairPipeline.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace
{
ShaderPairPipelineConfig ConfigWithPush(std::uint32_t pushConstantBytes)
{
    ShaderPairPipelineConfig config;
    config.Name = "Test/Pair";
    config.PushConstantBytes = pushConstantBytes;
    return config;
}
}

TEST(ShaderPairPipeline, RefusesAPushBlockOverTheGuaranteedBytes)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };
    ShaderPairPipeline pair;

    EXPECT_FALSE(pair.Setup(services, ConfigWithPush(kGuaranteedPushConstantBytes + 1),
                            &logging.GetLogger("Test pass")));
    EXPECT_EQ(logged.Count(LogLevel::Error, "push constant block is over the"), 1u);
    EXPECT_EQ(logged.Count(LogLevel::Error, "setup failed"), 0u);
}

TEST(ShaderPairPipeline, RefusesAnEmptyPushBlock)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };
    ShaderPairPipeline pair;

    EXPECT_FALSE(pair.Setup(services, ConfigWithPush(0), &logging.GetLogger("Test pass")));
    EXPECT_FALSE(pair.IsReady());
    ASSERT_EQ(logged.Errors().size(), 1u);
    EXPECT_NE(logged.Errors()[0].find("Test/Pair: no push constant block declared"), std::string::npos);
}

// Without a device service the pair is inert, names the missing service once on its pass's
// logger, and builds nothing.
TEST(ShaderPairPipeline, WithoutADeviceItIsInertAndBuildsNothing)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };
    Logger& passLog = logging.GetLogger("Test pass");
    ShaderPairPipeline pair;

    EXPECT_FALSE(pair.Setup(services, ConfigWithPush(16), &passLog));
    EXPECT_FALSE(pair.IsReady());
    EXPECT_EQ(pair.Build(GraphicsPipelineDesc{}, AttachmentFormatKey{ .Color = VK_FORMAT_B8G8R8A8_SRGB }),
              VK_NULL_HANDLE);

    ASSERT_EQ(logged.Errors().size(), 1u);
    EXPECT_EQ(logged.From(passLog.GetCategory()).size(), 1u);
    EXPECT_NE(logged.Errors()[0].find("Test/Pair: no device service"), std::string::npos);
}

TEST(ShaderPairPipeline, SetupAgainAfterAFailureStaysInertAndLogsEachFailure)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };
    Logger& passLog = logging.GetLogger("Test pass");
    ShaderPairPipeline pair;

    EXPECT_FALSE(pair.Setup(services, ConfigWithPush(16), &passLog));
    EXPECT_FALSE(pair.Setup(services, ConfigWithPush(16), &passLog));
    pair.Teardown();
    pair.Teardown();

    EXPECT_FALSE(pair.IsReady());
    EXPECT_EQ(pair.GetLayout(), VK_NULL_HANDLE);
    EXPECT_EQ(logged.Count(LogLevel::Error, "no device service"), 2u);
}

TEST(ShaderPairPipeline, AnInertPairFillsNoVariants)
{
    ShaderPairPipeline pair;
    PipelineVariantSet<2, AttachmentFormatKey> variants;
    const AttachmentFormatKey formats{ VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_D32_SFLOAT, VK_FORMAT_UNDEFINED };
    int stateRequests = 0;

    EXPECT_FALSE(pair.EnsureVariants(variants, formats, [&](std::size_t) {
        ++stateRequests;
        return GraphicsPipelineDesc{};
    }));
    EXPECT_EQ(stateRequests, 0);
    EXPECT_EQ(variants.Get(0), VK_NULL_HANDLE);
    EXPECT_EQ(variants.Get(1), VK_NULL_HANDLE);
}

// A block of the wrong size is refused before it reaches the command buffer, which a null
// handle and no loaded Vulkan would crash on, and the refusal is logged once.
TEST(ShaderPairPipeline, ABlockOfTheWrongSizeIsNotPushedAndLoggedOnce)
{
    struct FourBytes
    {
        std::uint32_t Value = 0;
    };

    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };
    ShaderPairPipeline pair;
    EXPECT_FALSE(pair.Setup(services, ConfigWithPush(0), &logging.GetLogger("Test pass")));

    pair.Push(VK_NULL_HANDLE, FourBytes{});
    pair.Push(VK_NULL_HANDLE, FourBytes{});

    EXPECT_EQ(logged.Count(LogLevel::Error, "a 4-byte block was pushed to a 0-byte push constant range"), 1u);
}
