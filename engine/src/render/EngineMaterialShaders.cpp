#include <render/EngineMaterialShaders.h>

#include <render/MaterialShaderCatalog.h>
#include <shaders/kSenchaFluidSurfaceFragSpv.h>

#include <cstdint>
#include <span>

void RegisterEngineMaterialShaders(MaterialShaderCatalog& catalog)
{
    (void)catalog.Register(MaterialShaderDesc{
        .Name = kFluidSurfaceShaderName,
        .FragmentSpirv =
            std::span<const std::uint32_t>(kSenchaFluidSurfaceFragSpv, kSenchaFluidSurfaceFragSpvWordCount),
        .Reads = { .Depth = true, .Color = true },
    });
}
