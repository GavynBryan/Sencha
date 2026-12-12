#include <graphics/vulkan/LinkedViewRecorder.h>
#include <graphics/vulkan/RenderScope.h>

#include <gtest/gtest.h>

// A linked view records through the scene's pipelines, each compiled for one set
// of attachment formats: its scope must declare exactly the scene scope's.
TEST(LinkedViewScope, ItsFormatsAreTheSceneScopes)
{
    for (const VkFormat depth : { VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT })
    {
        FrameContext scene{};
        scene.TargetFormat = kSceneColorFormat;
        scene.DepthFormat = depth;
        scene.StencilFormat = depth == VK_FORMAT_D32_SFLOAT_S8_UINT ? depth : VK_FORMAT_UNDEFINED;
        RenderTargetView target{};
        target.Extent = VkExtent2D{ 640, 360 };

        const FrameContext inner = MakeScopeContext(FrameContext{}, MakeLinkedViewScopeDesc(target, scene));
        EXPECT_EQ(inner.AttachmentFormats(), scene.AttachmentFormats()) << depth;
        EXPECT_EQ(inner.TargetExtent.width, 640u);
        EXPECT_EQ(inner.Scissor.extent.width, 0u) << "a scope starts with no scissor of its own";
    }
}
