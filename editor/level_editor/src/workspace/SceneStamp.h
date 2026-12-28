#pragma once

#include "document/EditorDocument.h"

#include <world/registry/Registry.h>

#include <cstdint>

// Which scene, and how it stood: what is worked out from a scene holds while its stamp is the same.
struct SceneStamp
{
    std::uint64_t Scene = 0;
    std::uint64_t Revision = 0;
    // Moves without a revision when placed prefabs are read again.
    std::uint64_t Structure = 0;

    [[nodiscard]] static SceneStamp Of(const EditorDocument& scene)
    {
        return { scene.Instance(), scene.Revision(), scene.GetRegistry().Components.StructuralVersion() };
    }
    friend bool operator==(const SceneStamp&, const SceneStamp&) = default;
};
