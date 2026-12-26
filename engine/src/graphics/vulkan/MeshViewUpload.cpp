#include <graphics/vulkan/MeshViewUpload.h>

#include <render/CameraProjection.h>
#include <render/EyeRelativeViewProjection.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

// Each field starts where the one before it ends, as std140 has it in the GLSL mirror: the compiler has
// put in no padding of its own.
static_assert(offsetof(MeshViewUniforms, EyeRelativeViewProjection) == 0);
static_assert(offsetof(MeshViewUniforms, ViewPositionTime)
              == offsetof(MeshViewUniforms, EyeRelativeViewProjection) + sizeof(Mat4));
static_assert(offsetof(MeshViewUniforms, AmbientSky)
              == offsetof(MeshViewUniforms, ViewPositionTime) + sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, AmbientGround)
              == offsetof(MeshViewUniforms, AmbientSky) + sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, SceneDepthTerms)
              == offsetof(MeshViewUniforms, AmbientGround) + sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, DiffuseWrap)
              == offsetof(MeshViewUniforms, SceneDepthTerms) + 4 * sizeof(float));
static_assert(offsetof(MeshViewUniforms, LightCount)
              == offsetof(MeshViewUniforms, DiffuseWrap) + 4 * sizeof(float));
// LightCount, LightImageCount, SceneColorIndex and MirroredIndex fill one 16-byte slot, so the light array lands
// aligned with no hidden pad.
static_assert(offsetof(MeshViewUniforms, Lights)
              == offsetof(MeshViewUniforms, LightCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, SpotShadowCount)
              == offsetof(MeshViewUniforms, Lights) + sizeof(GpuLight) * kMaxForwardLights);
// Count plus three more scalars (BakedAoEnabled and two pads) per section, so
// each array starts on the 16-byte boundary std140 gives its GLSL twin.
static_assert(offsetof(MeshViewUniforms, SpotShadows)
              == offsetof(MeshViewUniforms, SpotShadowCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, PointShadowCount)
              == offsetof(MeshViewUniforms, SpotShadows)
                     + sizeof(GpuSpotShadow) * kMaxSpotShadows);
static_assert(offsetof(MeshViewUniforms, PointShadows)
              == offsetof(MeshViewUniforms, PointShadowCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, ProbeVolumeCount)
              == offsetof(MeshViewUniforms, PointShadows)
                     + sizeof(GpuPointShadow) * kMaxPointShadows);
static_assert(offsetof(MeshViewUniforms, ProbeVolumes)
              == offsetof(MeshViewUniforms, ProbeVolumeCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, DebugView)
              == offsetof(MeshViewUniforms, ProbeVolumes)
                     + sizeof(GpuProbeVolume) * kMaxActiveProbeVolumes);
static_assert(offsetof(MeshViewUniforms, LightImageCount)
              == offsetof(MeshViewUniforms, LightCount) + sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, FluidRippleU)
              == offsetof(MeshViewUniforms, DebugView) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, ReflectionVolumeCount)
              == offsetof(MeshViewUniforms, ProbeVolumeCount) + sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, ReflectionVolumes)
              == offsetof(MeshViewUniforms, FluidRippleU) + 2 * sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, LightImages)
              == offsetof(MeshViewUniforms, ReflectionVolumes) + sizeof(GpuReflectionVolume) * kMaxReflectionCubes);
static_assert(offsetof(MeshViewUniforms, OpeningCuts)
              == offsetof(MeshViewUniforms, LightImages) + sizeof(GpuLightImage) * kMaxLightImages);
static_assert(sizeof(MeshViewUniforms)
              == offsetof(MeshViewUniforms, OpeningCuts) + sizeof(OpeningCut) * kMaxOpeningCuts);
static_assert(offsetof(OpeningCut, Origin) == 0);
static_assert(offsetof(OpeningCut, NormalAndHalfThickness) == 16);
static_assert(offsetof(OpeningCut, RightAndHalfExtent) == 32);
static_assert(offsetof(OpeningCut, UpAndHalfExtent) == 48);
static_assert(offsetof(GpuLightImage, Light) == 0);
static_assert(offsetof(GpuLightImage, NormalDepth) == 64);
static_assert(offsetof(GpuLightImage, Across) == 80);
static_assert(offsetof(GpuLightImage, Up) == 96);
static_assert(offsetof(GpuReflectionVolume, BoxMinSlot) == 0);
static_assert(offsetof(GpuReflectionVolume, BoxMaxWeight) == 16);
static_assert(offsetof(GpuReflectionVolume, CapturePoint) == 32);
static_assert(sizeof(GpuSpotShadow) == 96);
static_assert(offsetof(GpuSpotShadow, ViewProjection) == 0);
static_assert(offsetof(GpuSpotShadow, AtlasScaleBias) == 64);
static_assert(offsetof(GpuSpotShadow, SamplingParams) == 80);
static_assert(sizeof(GpuPointShadow) == 32);
static_assert(offsetof(GpuPointShadow, PositionFar) == 0);
static_assert(offsetof(GpuPointShadow, Params) == 16);
static_assert(sizeof(MeshViewUniforms) == 8064);
static_assert(offsetof(GpuLight, PositionRange) == 0);
static_assert(offsetof(GpuLight, DirectionCone) == 16);
static_assert(offsetof(GpuLight, ColorIntensity) == 32);
static_assert(offsetof(GpuLight, Type) == 48);
static_assert(offsetof(GpuLight, ShadowIndex) == 52);
static_assert(offsetof(GpuLight, ConeScale) == 56);
static_assert(offsetof(GpuLight, ConeOffset) == 60);

MeshViewUniforms MeshViewUniformsOf(const FrameContext& frame, const CameraRenderData& camera,
                                    const RenderLightSet& lights)
{
    MeshViewUniforms uniforms{};
    const EyeRelativeView eyeView = MakeEyeRelativeViewProjection(camera);
    uniforms.EyeRelativeViewProjection = eyeView.Matrix;
    uniforms.ViewPositionTime = eyeView.Eye;
    uniforms.ViewPositionTime.W = static_cast<float>(camera.TimeSeconds);
    uniforms.SceneDepthTerms = DepthTermsOf(camera.Projection);
    uniforms.SceneDepthIndex = frame.SceneDepthBindless;
    uniforms.SceneColorIndex = frame.SceneColorBindless;
    uniforms.MirroredIndex = frame.MirroredBindless;
    uniforms.AmbientSky = Vec4(lights.AmbientSky.X, lights.AmbientSky.Y, lights.AmbientSky.Z, 0.0f);
    uniforms.AmbientGround = Vec4(lights.AmbientGround.X, lights.AmbientGround.Y, lights.AmbientGround.Z, 0.0f);
    uniforms.DiffuseWrap = lights.DiffuseWrap;
    uniforms.MinAmbient = lights.MinAmbient;
    uniforms.ShadowDarkness = lights.ShadowDarkness;
    uniforms.BakedDirectEnabled = lights.BakedDirectEnabled ? 1u : 0u;
    uniforms.BakedAoEnabled = lights.BakedAoEnabled ? 1u : 0u;

    const std::uint32_t lightCount =
        lights.Count < kMaxForwardLights ? lights.Count : kMaxForwardLights;
    uniforms.LightCount = lightCount;
    std::memcpy(uniforms.Lights, lights.Lights, sizeof(GpuLight) * lightCount);

    const std::uint32_t shadowCount =
        lights.SpotShadowCount < kMaxSpotShadows
            ? lights.SpotShadowCount
            : kMaxSpotShadows;
    uniforms.SpotShadowCount = shadowCount;
    for (std::uint32_t index = 0; index < shadowCount; ++index)
    {
        uniforms.SpotShadows[index].ViewProjection =
            lights.SpotShadows[index].ViewProjection.Transposed();
        uniforms.SpotShadows[index].AtlasScaleBias =
            lights.SpotShadows[index].AtlasScaleBias;
        uniforms.SpotShadows[index].SamplingParams =
            lights.SpotShadows[index].SamplingParams;
    }

    const std::uint32_t pointShadowCount =
        lights.PointShadowCount < kMaxPointShadows
            ? lights.PointShadowCount
            : kMaxPointShadows;
    uniforms.PointShadowCount = pointShadowCount;
    for (std::uint32_t index = 0; index < pointShadowCount; ++index)
    {
        uniforms.PointShadows[index].PositionFar =
            lights.PointShadows[index].PositionFar;
        uniforms.PointShadows[index].Params =
            lights.PointShadows[index].Params;
    }

    const std::uint32_t probeVolumeCount =
        lights.ProbeVolumeCount < kMaxActiveProbeVolumes
            ? lights.ProbeVolumeCount
            : kMaxActiveProbeVolumes;
    uniforms.ProbeVolumeCount = probeVolumeCount;
    std::memcpy(uniforms.ProbeVolumes, lights.ProbeVolumes,
                sizeof(GpuProbeVolume) * probeVolumeCount);

    uniforms.ReflectionVolumeCount = lights.ReflectionVolumeCount;
    std::memcpy(uniforms.ReflectionVolumes, lights.ReflectionVolumes,
                sizeof(GpuReflectionVolume) * lights.ReflectionVolumeCount);

    const std::uint32_t imageCount = std::min(lights.LightImageCount, kMaxLightImages);
    uniforms.LightImageCount = imageCount;
    std::memcpy(uniforms.LightImages, lights.LightImages, sizeof(GpuLightImage) * imageCount);
    return uniforms;
}

std::optional<VkDeviceSize> UploadMeshViewUniforms(GpuFrameScratch& scratch, ScratchTag tag,
                                                   const MeshViewUniforms& uniforms, std::span<const OpeningCut> cuts)
{
    const auto allocation = scratch.AllocateUniform(sizeof(MeshViewUniforms), tag);
    if (!allocation.IsValid())
        return std::nullopt;
    const std::size_t used = offsetof(MeshViewUniforms, LightImages) + sizeof(GpuLightImage) * uniforms.LightImageCount;
    std::memcpy(allocation.Mapped, &uniforms, used);
    if (!cuts.empty())
        std::memcpy(static_cast<std::byte*>(allocation.Mapped) + offsetof(MeshViewUniforms, OpeningCuts), cuts.data(),
                    cuts.size_bytes());
    return allocation.Offset;
}
