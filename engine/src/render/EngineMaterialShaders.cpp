#include <render/EngineMaterialShaders.h>

#include <render/MaterialShaderCatalog.h>
#include <shaders/kSenchaFluidMirroredFragSpv.h>
#include <shaders/kSenchaFluidSurfaceFragSpv.h>
#include <shaders/kSenchaFluidSurfaceVertClipDistanceSpv.h>
#include <shaders/kSenchaFluidSurfaceVertSpv.h>

#include <cstdint>
#include <span>

void RegisterEngineMaterialShaders(MaterialShaderCatalog& catalog)
{
    (void)catalog.Register(MaterialShaderDesc{
        .Name = kFluidSurfaceShaderName,
        .FragmentSpirv =
            std::span<const std::uint32_t>(kSenchaFluidSurfaceFragSpv, kSenchaFluidSurfaceFragSpvWordCount),
        .Reads = { .Depth = true, .Color = true },
        .VertexSpirv = std::span<const std::uint32_t>(kSenchaFluidSurfaceVertSpv, kSenchaFluidSurfaceVertSpvWordCount),
        .VertexClipDistanceSpirv = std::span<const std::uint32_t>(kSenchaFluidSurfaceVertClipDistanceSpv,
                                                                  kSenchaFluidSurfaceVertClipDistanceSpvWordCount),
        .MirroredFragmentSpirv =
            std::span<const std::uint32_t>(kSenchaFluidMirroredFragSpv, kSenchaFluidMirroredFragSpvWordCount),
    });
}
