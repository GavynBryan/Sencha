#include <graphics/vulkan/SceneViewScope.h>

#include <gtest/gtest.h>

// A view drawn into its own target records through the scene's pipelines, each compiled for one set
// of attachment formats: its scope must declare exactly the scene scope's.
TEST(SceneViewScope, ItsFormatsAreTheSceneScopes)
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
            MakeScopeContext(FrameContext{}, MakeSceneViewScopeDesc(target, scene, VkRect2D{ {}, { 640, 360 } }));
        EXPECT_EQ(inner.AttachmentFormats(), scene.AttachmentFormats()) << depth;
        EXPECT_EQ(inner.TargetExtent.width, 640u);
        EXPECT_EQ(inner.Scissor.extent.width, 0u) << "a scope starts with no scissor of its own";
    }
}

// A view opens its scope, and so clears, over its area alone, while its passes
// still draw with the whole target's extent, so the image lines up with the target.
TEST(SceneViewScope, ItOpensAndClearsOnlyItsAreaAndDrawsWithTheWholeExtent)
{
    FrameContext scene{};
    scene.TargetFormat = kSceneColorFormat;
    scene.DepthFormat = VK_FORMAT_D32_SFLOAT;
    RenderTargetView target{};
    target.Extent = VkExtent2D{ 1280, 720 };
    const VkRect2D area{ { 400, 120 }, { 300, 200 } };

    const RenderScopeDesc desc = MakeSceneViewScopeDesc(target, scene, area);
    EXPECT_EQ(desc.Area.offset.x, 400);
    EXPECT_EQ(desc.Area.offset.y, 120);
    EXPECT_EQ(desc.Area.extent.width, 300u);
    EXPECT_EQ(desc.Area.extent.height, 200u);
    EXPECT_EQ(desc.Color.LoadOp, VK_ATTACHMENT_LOAD_OP_CLEAR);

    const FrameContext passes = MakeSceneViewPassContext(MakeScopeContext(FrameContext{}, desc), desc, target.Extent);
    EXPECT_EQ(passes.TargetExtent.width, 1280u);
    EXPECT_EQ(passes.TargetExtent.height, 720u);
    const VkRect2D drawn = ScissorOf(passes);
    EXPECT_EQ(drawn.offset.x, 400);
    EXPECT_EQ(drawn.offset.y, 120);
    EXPECT_EQ(drawn.extent.width, 300u);
    EXPECT_EQ(drawn.extent.height, 200u);
    EXPECT_EQ(passes.AttachmentFormats(), scene.AttachmentFormats());
}
