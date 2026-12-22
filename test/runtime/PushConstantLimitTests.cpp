#include "CapturedLog.h"

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/BufferlessPass.h>
#include <graphics/vulkan/FullscreenPass.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/Renderer.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>

namespace
{
constexpr std::string_view kOverTheLimit = "push constant block is over the";

bool SetUpBufferless(const RendererServices& services, std::uint32_t pushConstantBytes)
{
    BufferlessPassConfig config;
    config.Name = "Test/Bufferless";
    config.PushConstantBytes = pushConstantBytes;
    BufferlessPass pass;
    return pass.Setup(services, config);
}
}

// With no device every setup fails; only a block past the limit is refused for its size.
TEST(PushConstantLimit, ABufferlessPassRefusesABlockOverTheGuaranteedBytes)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };

    EXPECT_FALSE(SetUpBufferless(services, kGuaranteedPushConstantBytes));
    EXPECT_EQ(logged.Count(LogLevel::Error, kOverTheLimit), 0u);

    EXPECT_FALSE(SetUpBufferless(services, kGuaranteedPushConstantBytes + 1));
    EXPECT_EQ(logged.Count(LogLevel::Error, kOverTheLimit), 1u);
}

TEST(PushConstantLimit, AFullscreenPassRefusesABlockOverTheGuaranteedBytes)
{
    LoggingProvider logging;
    CapturedLog& logged = logging.AddSink<CapturedLog>();
    const RendererServices services{ .Logging = &logging };
    FullscreenPass pass;

    EXPECT_FALSE(pass.Setup(services, kGuaranteedPushConstantBytes));
    EXPECT_EQ(logged.Count(LogLevel::Error, kOverTheLimit), 0u);

    EXPECT_FALSE(pass.Setup(services, kGuaranteedPushConstantBytes + 1));
    EXPECT_EQ(logged.Count(LogLevel::Error, kOverTheLimit), 1u);
}
