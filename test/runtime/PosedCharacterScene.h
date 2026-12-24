#pragma once

// A zone of characters skinned to one skeleton, posed by hand rather than by a rig, for
// tests of what extraction does with a pose.

#include <anim/AnimPosePool.h>
#include <anim/AnimPoseState.h>
#include <anim/AnimRigComposition.h>
#include <anim/SkeletonCache.h>
#include <anim/SkinningPalette.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/SkinnedPoseFrameData.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/skinned_mesh/SkinnedMeshBounds.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <array>
#include <vector>

// A skeleton at bind and the vertices skinned to it.
struct SkinnedBody
{
    SkeletonData Skeleton;
    std::vector<StaticMeshVertex> Vertices;
    std::vector<MeshSkinInfluence> Influences;

    void AddJoint(int parent, Vec3d offset)
    {
        SkeletonJoint joint;
        joint.ParentIndex = parent;
        joint.BindTranslation = offset;
        Skeleton.Joints.push_back(joint);
        std::vector<Mat4> bind;
        BuildBindModelTransforms(Skeleton, bind);
        Skeleton.Joints.back().InverseBind = bind.back().AffineInverse();
    }

    void AddVertex(Vec3d at, MeshSkinInfluence influence)
    {
        StaticMeshVertex vertex;
        vertex.Position = at;
        Vertices.push_back(vertex);
        Influences.push_back(influence);
    }

    [[nodiscard]] std::vector<Transform3f> BindPose() const
    {
        std::vector<Transform3f> pose;
        for (const SkeletonJoint& joint : Skeleton.Joints)
            pose.emplace_back(joint.BindTranslation, joint.BindRotation, joint.BindScale);
        return pose;
    }

    [[nodiscard]] std::vector<SkinnedJointBox> JointBoxes() const
    {
        return BuildSkinnedJointBoxes(Vertices, Influences, Skeleton);
    }

    // A vertex where skinning puts it under a model-space pose.
    [[nodiscard]] Vec3d Skinned(std::size_t vertex, std::span<const Mat4> model) const
    {
        Vec3d at{};
        const MeshSkinInfluence& influence = Influences[vertex];
        for (std::size_t i = 0; i < std::size(influence.Joints); ++i)
        {
            const std::uint16_t joint = influence.Joints[i];
            const Mat4 skin = model[joint] * Skeleton.Joints[joint].InverseBind;
            at += skin.TransformPoint(Vertices[vertex].Position) * (static_cast<float>(influence.Weights[i]) / 255.0f);
        }
        return at;
    }
};

struct PosedCharacterScene
{
    static constexpr StoragePartitionId kZone{ 3 };

    LoggingProvider Logging;
    SkeletonCache Skeletons;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    SkinnedMeshCache SkinnedMeshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    RenderExtractCaches Caches{ Meshes, Materials, MaterialSets, nullptr, &SkinnedMeshes, &Skeletons };
    World Entities;
    StoragePartitionSet Zone;
    SkeletonHandle Skeleton;
    SkinnedMeshComponent Mesh;
    RenderExtractionSystem Extraction;
    std::uint32_t Joints = 0;

    explicit PosedCharacterScene(SkinnedBody body)
    {
        Zone.Add(kZone);
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<AnimDrawnPoseConsumer>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<AnimPoseState>();
        Entities.AddResource<AnimPosePool>();

        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d::Empty();
        for (const StaticMeshVertex& vertex : body.Vertices)
            mesh.LocalBounds.ExpandToInclude(vertex.Position);
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        Joints = static_cast<std::uint32_t>(body.Skeleton.Joints.size());
        MeshSkinning skinning;
        skinning.JointCount = Joints;
        skinning.Influences = body.Influences;
        std::vector<SkinnedJointBox> boxes = body.JointBoxes();
        Skeleton = Skeletons.Register("asset://test/body.sskel", std::move(body.Skeleton));
        Mesh.Mesh = SkinnedMeshes.Adopt("body", mesh, BufferHandle{}, skinning,
                                        Skeletons.AcquireOwned("asset://test/body.sskel"), std::move(boxes));
        const std::array<MaterialHandle, 1> slots{ Materials.Create(Material{}) };
        Mesh.Materials = MaterialSets.Acquire(slots);
    }

    EntityId Character(Vec3d at)
    {
        const EntityId entity = Entities.CreateEntity(kZone);
        WorldTransform placed{};
        placed.Value.Position = at;
        Entities.AddComponent(entity, placed);
        Entities.AddComponent(entity, Mesh);
        return entity;
    }

    EntityId Character(Vec3d at, const std::vector<Transform3f>& previous, const std::vector<Transform3f>& current)
    {
        const EntityId entity = Character(at);
        AnimPosePool& pool = Entities.GetResource<AnimPosePool>();
        AnimPoseState state;
        state.Slot = pool.Allocate(entity);
        Entities.AddComponent(entity, state);
        AnimPosePool::Slot& slot = *pool.Find(state.Slot, entity);
        slot.Shape(Joints, 1);
        slot.Skeleton = Skeleton;
        slot.Simulated.Advance(previous, 0);
        slot.Simulated.Advance(current, 1);
        return entity;
    }

    [[nodiscard]] RenderQueue Drawn(const CameraRenderData& eye, double alpha = 1.0, OutlineFrame* outlines = nullptr)
    {
        RenderQueue queue;
        SkinnedPoseFrameData poses;
        Extraction.Extract(Entities, Zone, Caches, eye, queue, alpha, &poses, outlines);
        return queue;
    }
};
