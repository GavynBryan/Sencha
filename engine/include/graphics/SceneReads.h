#pragma once

// What a blended surface's shader reads of the opaque scene it is drawn over. Each costs the frames
// it is wanted on, and nothing on the others (docs/renderer/frame.md).
struct SceneReads
{
    // How far behind it the scene lies.
    bool Depth = false;
    // What the scene looks like, from a copy: an image cannot be read while it is drawn into.
    bool Color = false;
    // What it mirrors, which its shader's mirrored stage draws beforehand from both of those. Registering a
    // shader sets it by whether there is such a stage, whatever the description says.
    bool Mirrored = false;

    [[nodiscard]] constexpr bool Any() const { return Depth || Color || Mirrored; }
    [[nodiscard]] friend constexpr SceneReads operator|(SceneReads a, SceneReads b)
    {
        return { .Depth = a.Depth || b.Depth,
                 .Color = a.Color || b.Color,
                 .Mirrored = a.Mirrored || b.Mirrored };
    }
    friend constexpr bool operator==(SceneReads, SceneReads) = default;
};
