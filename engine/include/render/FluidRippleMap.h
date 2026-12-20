#pragma once

#include <math/Vec.h>
#include <render/FluidRipples.h>

#include <cstdint>
#include <span>
#include <vector>

struct CameraRenderData;
struct Gravity;

// A ring by its place on the map, in metres from the map's corner.
struct MappedFluidRipple
{
    float CentreU = 0.0f;
    float CentreV = 0.0f;
    FluidRippleShape Shape;
};

// How the frame's rings lean every level surface near the main camera, as one texture all of the
// frame's views sample. Extraction lays it out, FluidRippleRenderFeature draws it, and
// MeshForwardPass hands it to surfaces. Docs: docs/physics/fluid-volumes.md.
struct FluidRippleMap
{
    // Its side, and how far ahead of the eye its middle lies.
    static constexpr float kMetres = 48.0f;
    static constexpr float kAheadMetres = 16.0f;
    static constexpr std::uint32_t kTexels = 1024;

    // Takes a world point to its place on the map, from 0 to 1 along each of its axes: the place along the
    // first is U.Dot(Vec4(x, y, z, 1)).
    Vec4 U;
    Vec4 V;
    std::vector<MappedFluidRipple> Rings;
    // Of what the feature drew. UINT32_MAX while there are no rings, and then nothing samples it.
    std::uint32_t TextureIndex = UINT32_MAX;

    void Clear();
    // Around `eye`, level, with those of `ripples` that reach it and are not spent.
    void LayOut(std::span<const FluidRipple> ripples, const CameraRenderData& eye, const Gravity& gravity);
};
