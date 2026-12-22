#include "CapturedLog.h"

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/ShaderPairPipeline.h>

#include <gtest/gtest.h>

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

// No device: the pair is inert, says so once in its pass's name and on its pass's logger, and builds nothing.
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
    EXPECT_NE(logged.Errors()[0].find("Test/Pair: setup failed"), std::string::npos);
}
