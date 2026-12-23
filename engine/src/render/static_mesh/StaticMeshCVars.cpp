#include <render/static_mesh/StaticMeshCVars.h>

#include <core/console/ConsoleRegistry.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <cstddef>
#include <cstdint>
#include <variant>

void RegisterStaticMeshCVars(ConsoleRegistry& console, StaticMeshCache& meshes)
{
    constexpr auto standard = static_cast<std::int64_t>(kDefaultMaxKeptTriangleBytes);
    constexpr double most = 1024.0 * 1024.0 * 1024.0;
    (void)console.RegisterCVar({
        .Name = "decals.max_receiver_bytes",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = standard,
        .CurrentValue = standard,
        .Flags = CVarFlags::None,
        .Help = "The most main memory, in bytes, for the triangles loaded meshes keep so that decals can be cut from "
                "them while the game runs. A mesh loaded past it keeps none until it is loaded again. A change "
                "counts from the next mesh loaded.",
        .Source = { "engine" },
        .Min = 0.0,
        .Max = most,
        .OnChange = [&meshes](const CVarChangeContext& change) {
            meshes.SetMaxKeptTriangleBytes(static_cast<std::size_t>(std::get<std::int64_t>(change.NewValue)));
        },
    });
}
