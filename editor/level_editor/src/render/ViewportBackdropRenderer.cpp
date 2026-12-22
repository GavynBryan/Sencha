#include "ViewportBackdropRenderer.h"

#include "viewport/EditorViewport.h"

#include <math/SrgbColor.h>
#include <shaders/kViewportBackdropFragSpv.h>

#include <span>

namespace
{
struct BackdropPushConstants
{
    Vec4 TopColor; // linear RGBA
    Vec4 BotColor; // linear RGBA
};
static_assert(sizeof(BackdropPushConstants) == 32, "BackdropPushConstants must be 32 bytes");
}

void ViewportBackdropRenderer::Setup(const RendererServices& services)
{
    BufferlessPassConfig config;
    config.Name = "Editor/ViewportBackdrop";
    config.FragmentSpirv = { kViewportBackdropFragSpv, kViewportBackdropFragSpvWordCount };
    config.PushConstantBytes = sizeof(BackdropPushConstants);
    (void)Pass.Setup(services, config);
}

void ViewportBackdropRenderer::DrawViewport(const FrameContext& frame, const EditorViewport& viewport,
                                            const OutputTransformParams& output)
{
    // Near-black backdrop. Perspective gets a faint top->horizon lift; ortho is flat.
    BackdropPushConstants push{};
    if (viewport.Camera.ActiveMode == EditorCamera::Mode::Perspective)
    {
        push.TopColor = SrgbHexToLinear(0x07090B);
        push.BotColor = SrgbHexToLinear(0x0C1417);
    }
    else
    {
        push.TopColor = SrgbHexToLinear(0x0A0D0F);
        push.BotColor = SrgbHexToLinear(0x0A0D0F);
    }
    for (int channel = 0; channel < 3; ++channel)
    {
        push.TopColor[channel] = SceneValueForDisplay(output, push.TopColor[channel]);
        push.BotColor[channel] = SceneValueForDisplay(output, push.BotColor[channel]);
    }

    Pass.Draw(frame, viewport.Region(), std::as_bytes(std::span{ &push, 1 }));
}
