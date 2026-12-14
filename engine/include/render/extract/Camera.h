#pragma once

#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <ecs/World.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Frustum.h>
#include <math/geometry/3d/Transform3d.h>
#include <graphics/RenderExtent.h>
#include <render/extract/ImageScope.h>

#include <cstdint>

//=============================================================================
// CameraRenderData
//
// Precomputed per-frame render matrices and frustum for the active camera.
// Built by CameraRenderDataSystem::Build() before extraction and passed
// read-only to render features and extraction systems.
//
// Matrices use Vulkan conventions: Y-flip and standard [0,1] depth.
//=============================================================================
struct CameraRenderData
{
    EntityId Entity;
    Mat4 View = Mat4::Identity();
    Mat4 Projection = Mat4::Identity();
    Mat4 ViewProjection = Mat4::Identity();
    Vec3d Position;
    double TimeSeconds = 0.0;
    Frustum ViewFrustum;

    // Mesh extraction skips this entity for this camera. It is derived per frame
    // from the camera's rig, never authored and never simulation state: which
    // entity a viewer must not see is a property of where that viewer sits.
    // Shadow extraction ignores it, so an excluded entity still casts its shadow.
    EntityId ExcludedEntity;
    // The image of it this camera skips: the one its eye stands in (ImageScope.h).
    std::uint64_t ExcludedImage = kImageWhereItStands;

    // Whether this camera skips `image` of an entity drawn as part of `presentedWith` (its
    // PresentedWith root, or invalid when it has none) as well as that of the excluded one.
    [[nodiscard]] bool Excludes(EntityId entity, EntityId presentedWith, std::uint64_t image) const
    {
        return ExcludedEntity.IsValid() && (entity == ExcludedEntity || presentedWith == ExcludedEntity)
            && image == ExcludedImage;
    }
};

struct PresentedFrame;

//=============================================================================
// CameraRenderDataSystem
//
// Stateless system that builds a CameraRenderData from the active camera
// entity. Returns false if there is no active camera, the entity is missing
// required components, or the target extent is zero.
//=============================================================================
class CameraRenderDataSystem
{
public:
    [[nodiscard]] static bool Build(const PresentedFrame& frame,
                                    const World& world,
                                    CameraRenderData& out);

    [[nodiscard]] static bool Build(const ActiveCameraService& activeCamera,
                                    const World& world,
                                    RenderExtent targetExtent,
                                    CameraRenderData& out,
                      double presentationAlpha = 1.0);
};
