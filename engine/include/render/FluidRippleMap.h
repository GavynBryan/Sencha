#pragma once

#include <graphics/BufferHandle.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/FluidImpulses.h>

#include <cstdint>
#include <vector>

struct CameraRenderData;
struct Gravity;

// Which part of the world's level surfaces a square of texels lies over. Its corner is on a whole texel,
// counted from the world's origin, so that what it holds moves over it without blurring.
struct FluidRipplePlace
{
    // Level, and square to each other.
    Vec3d AlongU = Vec3d::Zero();
    Vec3d AlongV = Vec3d::Zero();
    Vec2i Corner = Vec2i(0, 0);

    [[nodiscard]] bool SharesAxesWith(const FluidRipplePlace& other) const
    {
        return AlongU == other.AlongU && AlongV == other.AlongV;
    }
    // Texels from the corner.
    [[nodiscard]] Vec2d TexelOf(const Vec3d& point) const;
};

// A fluid's level top, or what is solid of one, as the mesh that draws it.
struct FluidRippleSurface
{
    BufferHandle VertexBuffer;
    BufferHandle IndexBuffer;
    std::uint32_t IndexCount = 0;
    Mat4 World = Mat4::Identity();
    bool IsSolid = false;

    [[nodiscard]] friend bool operator==(const FluidRippleSurface&, const FluidRippleSurface&) = default;
};

// How waves lean and lift every level surface near the main camera, as one texture all of the frame's
// views sample. FluidRippleExtraction says where it lies and what stirs it, FluidRippleRenderFeature
// moves the waves, and MeshForwardPass hands it to surfaces. Docs: docs/physics/fluid-volumes.md.
struct FluidRippleMap
{
    static constexpr std::uint32_t kTexels = 512;
    static constexpr float kTexelMetres = 0.0625f;
    static constexpr float kMetres = kTexelMetres * static_cast<float>(kTexels);
    // How far ahead of the eye its middle lies.
    static constexpr float kAheadMetres = 8.0f;

    FluidRipplePlace Place;
    double Seconds = 0.0;
    // Metres per second squared: waves run faster the harder the world pulls.
    float GravityStrength = 0.0f;
    std::vector<FluidImpulse> Impulses;
    // What the waves run on, and turn back at the edges of. The solid ones last, for they lie over the others.
    std::vector<FluidRippleSurface> Surfaces;
    // Whether a view sees any of it. Waves nobody sees do not move.
    bool IsSeen = false;

    // What the feature drew. It takes a world point to its place on the map, from 0 to 1 along each of its
    // axes: the place along the first is U.Dot(Vec4(x, y, z, 1)).
    Vec4 U;
    Vec4 V;
    // UINT32_MAX while the water is still, and then nothing samples it.
    std::uint32_t TextureIndex = UINT32_MAX;

    void Clear();
    // Sets U and V for a map drawn at `place`.
    void ShowAt(const FluidRipplePlace& place);
};

// Where a map around `eye` lies.
[[nodiscard]] FluidRipplePlace FluidRipplePlaceAround(const CameraRenderData& eye, const Gravity& gravity);
