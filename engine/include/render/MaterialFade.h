#pragma once

#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>

#include <span>
#include <vector>

// Its colours, factors and shader parameters lie between the two; its textures, shader and pass are those of `to`.
[[nodiscard]] Material MaterialBetween(const Material& from, const Material& to, float share);

// A material set of its own that fades from one list of materials to another: docs/renderer/material-fades.md.
class MaterialFade
{
public:
    MaterialFade(MaterialCache& materials, MaterialSetCache& sets, std::span<const MaterialHandle> first);

    // From what it shows now. `target` has a material for each of the first's.
    void To(std::span<const MaterialHandle> target, float seconds);
    void Advance(float seconds);

    // How much of the way it has gone, 0..1.
    [[nodiscard]] float Share() const;
    [[nodiscard]] MaterialSetHandle Set() const { return Worn.GetToken(); }

private:
    struct Part
    {
        MaterialCacheHandle Shown;
        MaterialCacheHandle Target;
        Material From{};
    };

    void Show();

    MaterialCache* Materials;
    std::vector<Part> Parts;
    Owned<MaterialSetHandle> Worn;
    float Seconds = 0.0f;
    float Elapsed = 0.0f;
};
