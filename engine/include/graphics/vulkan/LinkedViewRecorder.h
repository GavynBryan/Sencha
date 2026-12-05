#pragma once

#include <graphics/RenderExtent.h>
#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/LinkedViewSurfacePass.h>
#include <graphics/vulkan/ParticleMeshPass.h>
#include <graphics/vulkan/ParticlePass.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/SkyGradientPass.h>
#include <math/Mat.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewFrame.h>
#include <render/extract/ParticleExtraction.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

// What a linked view draws besides its meshes, as plain data.
struct LinkedViewDrawInputs
{
    PixelRect Scissor{};
    bool SkyEnabled = false;
    Mat4 InverseSkyViewProjection = Mat4::Identity();
    SkyGradientParams Sky{};
    Mat4 ViewProjection = Mat4::Identity();
    const ParticleRenderFrame* Particles = nullptr;
    ParticleMeshPushConstants ParticleMeshPush{};
    std::span<const LinkedViewSurfaceInstance> Surfaces{};
};

struct LinkedViewRecordResult
{
    ParticleDrawResult Particles{};
    ParticleMeshDrawResult ParticleMeshes{};
    LinkedViewSurfaceDrawResult Surfaces{};
};

struct LinkedViewTarget
{
    RenderTargetId Id{};
    RenderExtent Extent{};
    std::uint32_t Bindless = kNoLinkedViewTarget;
};

// The backend half of the linked views: one colour and depth target per view
// slot in the scene formats, written and sampled within the frame, and the
// passes that draw a view's sky, particles and the apertures it meets. The
// meshes are drawn by the caller's forward pass inside the scope Record opens.
// docs/renderer/linked-views.md, "Targets".
class LinkedViewRecorder
{
public:
    void Setup(const RendererServices& services);
    void Teardown();

    // Selects this frame's slots. Once per frame, before any Acquire.
    void BeginFrame(std::uint32_t frameInFlightIndex);

    // The slot's target at `extent` this frame, built if it is new or resized.
    // Nullopt when it cannot be made.
    [[nodiscard]] std::optional<LinkedViewTarget> Acquire(std::size_t slot, RenderExtent extent);
    // A slot no view drew into this frame. Its images go once the store's quiet
    // interval passes, so a view that flickers out does not rebuild its target.
    void NoteQuiet(std::size_t slot);

    // Opens the acquired slot's scope, scissored to the inputs, and records the
    // sky, the mesh particles, the apertures it meets, `drawMeshes`, then the
    // particles. Leaves the colour readable for the composite.
    void Record(const FrameContext& frame, std::size_t slot, const LinkedViewDrawInputs& inputs,
                const std::function<void(const FrameContext&)>& drawMeshes, LinkedViewRecordResult& result);

    [[nodiscard]] std::size_t ResidentTargets() const;
    // Colour and depth bytes one target of `extent` holds.
    [[nodiscard]] std::uint64_t TargetBytes(RenderExtent extent) const;

private:
    RendererServices Services{};
    FrameContext SceneFormats{};
    RenderTargetStore Targets;
    std::array<RenderTargetId, kMaxLinkedViews> Ids{};
    std::array<QuietInterval, kMaxLinkedViews> Quiet{};
    std::array<std::optional<RenderTargetView>, kMaxLinkedViews> Acquired{};
    SkyGradientPass Sky;
    ParticlePass Particles;
    ParticleMeshPass ParticleMeshes;
    LinkedViewSurfacePass Surfaces;
};
