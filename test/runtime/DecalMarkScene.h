#pragma once

#include "../support/CapturedLog.h"

#include <assets/static_mesh/MeshTriangles.h>
#include <assets/static_mesh/MeshValidation.h>
#include <assets/static_mesh/StaticMeshPrimitives.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <physics/components/RigidBody.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/MeshOverrides.h>
#include <render/StaticMeshComponent.h>
#include <render/decal_marks/DecalMarks.h>
#include <render/extract/StraddlingMeshes.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformPropagation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

// Things to leave marks on, and frames that draw them, with no GPU. Each frame checks that no slot is written while
// a frame under way still draws from it.
struct DecalMarkScene
{
    explicit DecalMarkScene(std::uint32_t framesInFlight = 2)
        : Marks(framesInFlight)
        , FramesInFlight(framesInFlight)
    {
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<Parent>();
        Entities.RegisterComponent<RigidBody>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Material decal;
        decal.AlphaMode = MaterialAlphaMode::Decal;
        (void)Materials.Register("asset://hole.smat", decal);
        PlainPaint = MaterialSets.Acquire(std::array{ Materials.Create(Material{}) });
    }

    // A box around the origin, all of one section.
    static MeshGeometry Slab(Vec3d size)
    {
        MeshGeometry mesh = StaticMeshPrimitives::BuildCube(1.0f);
        for (StaticMeshVertex& vertex : mesh.Vertices)
            for (int axis = 0; axis < 3; ++axis)
                vertex.Position[axis] *= size[axis];
        RecomputeMeshBounds(mesh);
        return mesh;
    }

    // Triangles in rows of ten in the plane z = 0, facing +Z, a tenth of a metre from one to the next and touching no other.
    static MeshGeometry Flakes(int count)
    {
        MeshGeometry mesh;
        std::vector<StaticMeshVertex> corners;
        std::vector<std::uint32_t> indices;
        for (int flake = 0; flake < count; ++flake)
        {
            const Vec3d at(0.1f * static_cast<float>(flake % 10), 0.1f * static_cast<float>(flake / 10), 0.0f);
            for (const Vec3d& corner : { Vec3d(0.0f, 0.0f, 0.0f), Vec3d(0.06f, 0.0f, 0.0f), Vec3d(0.0f, 0.06f, 0.0f) })
            {
                indices.push_back(static_cast<std::uint32_t>(corners.size()));
                corners.push_back({ .Position = at + corner, .Normal = Vec3d(0, 0, 1) });
            }
        }
        AppendMeshSection(mesh, corners, indices, 0);
        RecomputeMeshBounds(mesh);
        return mesh;
    }

    static GpuStaticMesh Resident(const MeshGeometry& geometry)
    {
        GpuStaticMesh mesh;
        mesh.LocalBounds = geometry.LocalBounds;
        mesh.Sections = geometry.Sections;
        return mesh;
    }

    StaticMeshHandle AddMesh(const MeshGeometry& geometry)
    {
        const std::string path = "asset://mesh" + std::to_string(++MeshesAdded) + ".smesh";
        return Meshes.Adopt(path, Resident(geometry), MeshTriangles(geometry));
    }

    EntityId Place(StaticMeshHandle mesh, const Vec3d& at, StoragePartitionId partition = PersistentStoragePartition)
    {
        const EntityId entity = PlaceNothing(at, partition);
        StaticMeshComponent drawn;
        drawn.Mesh = mesh;
        drawn.Materials = PlainPaint;
        Entities.AddComponent(entity, drawn);
        return entity;
    }

    EntityId PlaceNothing(const Vec3d& at, StoragePartitionId partition = PersistentStoragePartition)
    {
        const EntityId entity = Entities.CreateEntity(partition);
        LocalTransform local{};
        local.Value.Position = at;
        Entities.AddComponent(entity, local);
        WorldTransform placed{};
        placed.Value.Position = at;
        Entities.AddComponent(entity, placed);
        return entity;
    }

    void MakeMovable(EntityId entity) { Entities.AddComponent(entity, RigidBody{ .Motion = BodyMotion::Dynamic }); }

    // A wall ten metres wide whose front is the plane z = 0, facing +Z.
    EntityId PlaceWall() { return Place(AddMesh(Slab(Vec3d(10.0f, 10.0f, 0.2f))), Vec3d(0.0f, 0.0f, -0.1f)); }

    [[nodiscard]] DecalMarkRequest HoleAt(const Vec3d& point, EntityId target = {}, float size = 0.1f)
    {
        return { .Material = Materials.AcquireOwned("asset://hole.smat"),
                 .Box = { .Center = point, .Size = Vec3d(size, size, 0.1f) },
                 .Target = target };
    }

    [[nodiscard]] DecalMarkRequest OptionalHoleAt(const Vec3d& point)
    {
        DecalMarkRequest hole = HoleAt(point);
        hole.Priority = DecalMarkPriority::Optional;
        return hole;
    }

    // A place on the wall a metre and more from any other.
    static Vec3d Apart(std::size_t number)
    {
        return Vec3d(-4.5f + 0.3f * static_cast<float>(number % 31), -4.5f + 0.3f * static_cast<float>(number / 31), 0.0f);
    }

    [[nodiscard]] MarkSurroundings Around() const
    {
        return { .Entities = Entities,
                 .Meshes = Meshes,
                 .Materials = Materials,
                 .MaterialSets = MaterialSets,
                 .SkinnedMeshes = &SkinnedMeshes,
                 .Straddling = Straddling };
    }

    [[nodiscard]] std::vector<DecalMarkDraw> Drawn() const
    {
        std::vector<DecalMarkDraw> all;
        Entities.ForEachComponent<StaticMeshComponent>([&](EntityId entity, const StaticMeshComponent&) {
            const std::span<const DecalMarkDraw> on = Marks.On(entity);
            all.insert(all.end(), on.begin(), on.end());
        });
        return all;
    }

    // Extracts one frame while the window has no image to draw to, so none begins.
    void FrameWithoutImage()
    {
        Marks.Update(Around(), Seconds, { .Current = Begun, .RetiredThrough = Retired });
        for (const DecalSlotWrite& write : Marks.NewPieces())
            for (const FrameUnderWay& frame : UnderWay)
                EXPECT_FALSE(std::ranges::count(frame.Slots, write.Slot) > 0)
                    << "slot " << write.Slot << " is written while frame " << frame.Number << " draws from it";
    }

    // Waits for the oldest frame when all are under way, as the renderer does, then extracts one and begins it.
    void Frame()
    {
        if (Begun + 2 > FramesInFlight)
            Retired = std::max(Retired, Begun + 2 - FramesInFlight);
        while (!UnderWay.empty() && UnderWay.front().Number < Retired)
            UnderWay.pop_front();
        FrameWithoutImage();
        FrameUnderWay frame{ .Number = ++Begun, .Slots = {} };
        for (const DecalMarkDraw& draw : Drawn())
            frame.Slots.push_back(draw.Slot);
        UnderWay.push_back(std::move(frame));
    }

    // Leaves marks well apart on the wall and runs frames until they have landed.
    void FillWall(std::size_t marks, float lifetime = 0.0f)
    {
        for (std::size_t left = 0; left < marks; ++left)
        {
            if (left % kMostWaitingMarks == 0)
                LandAll();
            DecalMarkRequest hole = HoleAt(Apart(left));
            hole.LifetimeSeconds = lifetime;
            ASSERT_TRUE(Marks.Leave(std::move(hole)));
        }
        LandAll();
    }

    void LandAll()
    {
        do
            Frame();
        while (Marks.LastUpdate().Waiting > 0);
    }

    struct FrameUnderWay
    {
        std::uint64_t Number = 0;
        std::vector<std::uint32_t> Slots;
    };

    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    SkinnedMeshCache SkinnedMeshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    World Entities;
    MaterialSetHandle PlainPaint;
    std::vector<StraddlingMesh> Straddling;
    DecalMarks Marks;
    double Seconds = 0.0;

    std::uint32_t FramesInFlight;
    std::uint64_t Begun = 0;
    std::uint64_t Retired = 0;
    std::deque<FrameUnderWay> UnderWay;
    int MeshesAdded = 0;
};
