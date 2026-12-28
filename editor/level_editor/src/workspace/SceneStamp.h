#pragma once

#include "document/EditorDocument.h"

#include <world/registry/Registry.h>
#include <world/registry/RegistryId.h>

#include <cstdint>

// Which scene, and how it stood: what is worked out from a scene holds while its stamp is the same.
struct SceneStamp
{
    RegistryId Scene{};
    std::uint64_t Revision = 0;
    // Moves without a revision when placed prefabs are read again.
    std::uint64_t Structure = 0;

    [[nodiscard]] static SceneStamp Of(const EditorDocument& scene)
    {
        return { scene.GetRegistry().Id, scene.Revision(), scene.GetRegistry().Components.StructuralVersion() };
    }
    friend bool operator==(const SceneStamp&, const SceneStamp&) = default;
};
