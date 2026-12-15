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

        const FrameContext inner =
            MakeScopeContext(FrameContext{}, MakeLinkedViewScopeDesc(target, scene, PixelRect{ 0, 0, 640, 360 }));
        EXPECT_EQ(inner.AttachmentFormats(), scene.AttachmentFormats()) << depth;
        EXPECT_EQ(inner.TargetExtent.width, 640u);
        EXPECT_EQ(inner.Scissor.extent.width, 0u) << "a scope starts with no scissor of its own";
    }
}

// A view opens its scope, and so clears, over its scissor alone, while its passes
// still draw with the whole target's extent, so the image lines up with the screen.
TEST(LinkedViewScope, ItOpensAndClearsOnlyTheScissorAndDrawsWithTheWholeExtent)
{
    FrameContext scene{};
    scene.TargetFormat = kSceneColorFormat;
    scene.DepthFormat = VK_FORMAT_D32_SFLOAT;
    RenderTargetView target{};
    target.Extent = VkExtent2D{ 1280, 720 };
    const PixelRect scissor{ .X = 400, .Y = 120, .Width = 300, .Height = 200 };

    const RenderScopeDesc desc = MakeLinkedViewScopeDesc(target, scene, scissor);
    EXPECT_EQ(desc.Area.offset.x, 400);
    EXPECT_EQ(desc.Area.offset.y, 120);
    EXPECT_EQ(desc.Area.extent.width, 300u);
    EXPECT_EQ(desc.Area.extent.height, 200u);
    EXPECT_EQ(desc.Color.LoadOp, VK_ATTACHMENT_LOAD_OP_CLEAR);

    const FrameContext passes = MakeLinkedViewPassContext(MakeScopeContext(FrameContext{}, desc), desc, target.Extent);
    EXPECT_EQ(passes.TargetExtent.width, 1280u);
    EXPECT_EQ(passes.TargetExtent.height, 720u);
    const VkRect2D drawn = ScissorOf(passes);
    EXPECT_EQ(drawn.offset.x, 400);
    EXPECT_EQ(drawn.offset.y, 120);
    EXPECT_EQ(drawn.extent.width, 300u);
    EXPECT_EQ(drawn.extent.height, 200u);
    EXPECT_EQ(passes.AttachmentFormats(), scene.AttachmentFormats());
}
