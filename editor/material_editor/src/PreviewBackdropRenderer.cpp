#include "PreviewBackdropRenderer.h"

#include <shaders/kPreviewBackdropFragSpv.h>

#include <span>

namespace
{
struct BackdropPushConstants
{
    float ExtentX;  // target size in pixels
    float ExtentY;
    float CellPx;
    float GlowPx;
    Vec4 LineColor; // linear RGB; w = intensity
};
static_assert(sizeof(BackdropPushConstants) == 32, "BackdropPushConstants must be 32 bytes");
}

void PreviewBackdropRenderer::Setup(const RendererServices& services)
{
    BufferlessPassConfig config;
    config.Name = "Editor/PreviewBackdrop";
    config.FragmentSpirv = { kPreviewBackdropFragSpv, kPreviewBackdropFragSpvWordCount };
    config.PushConstantBytes = sizeof(BackdropPushConstants);
    (void)Pass.Setup(services, config);
}

void PreviewBackdropRenderer::Draw(const FrameContext& frame, const PreviewBackdropStyle& style)
{
    BackdropPushConstants push{};
    push.ExtentX   = static_cast<float>(frame.TargetExtent.width);
    push.ExtentY   = static_cast<float>(frame.TargetExtent.height);
    push.CellPx    = style.CellPx;
    push.GlowPx    = style.GlowPx;
    push.LineColor = style.LineColor;
    Pass.Draw(frame, Rect2d{ 0.0f, 0.0f, push.ExtentX, push.ExtentY }, std::as_bytes(std::span{ &push, 1 }));
}
