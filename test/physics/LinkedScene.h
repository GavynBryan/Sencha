#pragma once

#include "LinkCrossingHost.h"

#include <app/LinkTraversalSystem.h>
#include <carry/BodyCarrySystem.h>
#include <seat/SeatSystem.h>
#include <world/relocation/RelocationSerial.h>
#include <zone/ResolvedLinks.h>
#include <zone/ResolvedLinksSystem.h>
#include <zone_rules/EngineZoneRules.h>

#include <gtest/gtest.h>

#include <concepts>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

// One end of a doorway: an aperture in the face of a wall.
struct LinkedDoorEnd
{
    ZoneId Zone{};
    PersistentEntityId Aperture{};
    Vec3d Position = Vec3d::Zero();
    Quatf Facing = Quatf::Identity();
};

// A scene whose zones are joined by doorways, stepped by the engine's own link systems: a doorway at the first end
// leads out of the second, each in a wall that faces elsewhere.
template <typename Scene>
struct LinkedScene : Scene
{
    // The scene's seats and carries, where it has them, follow what goes through.
    LinkedScene()
        : LinkResolution(this->Runtime, nullptr, nullptr)
    {
        LinkTraversalSystem::Services services;
        services.Movers = &this->Step.GetCharacterMovers();
        services.Physics = &this->Simulation();
        services.Bodies = &this->Step.GetRigidBodies();
        services.AtApertures = &this->Step.GetBodiesAtApertures();
        if constexpr (requires(Scene& scene) { { scene.Seats } -> std::same_as<SeatSystem&>; })
            services.Seats = &this->Seats;
        if constexpr (requires(Scene& scene) { { scene.Carry } -> std::same_as<BodyCarrySystem&>; })
            services.Carry = &this->Carry;
        Traversal = std::make_unique<LinkTraversalSystem>(this->Runtime, std::move(services));
        RegisterEngineZoneRules(this->Entities());
    }

    // A doorway `halfOpening` metres each way from its middle, with a wall behind each end.
    WorldLink Doorway(LinkId id, const LinkedDoorEnd& a, const LinkedDoorEnd& b, float halfOpening,
                      std::uint32_t directions = DockDirectionBoth, LinkGravity gravity = LinkGravity::Preserved)
    {
        const Vec2d mouth{ halfOpening, halfOpening };
        Import(a.Zone, LinkCrossingTest::ApertureFacing(a.Aperture, a.Position, a.Facing, mouth));
        Import(b.Zone, LinkCrossingTest::ApertureFacing(b.Aperture, b.Position, b.Facing, mouth));
        WallBehind(a.Position, a.Facing);
        WallBehind(b.Position, b.Facing);
        WorldLink link = LinkCrossingTest::LinkBetween(id, a.Zone, a.Aperture, b.Zone, b.Aperture);
        link.Directions = directions;
        link.Gravity = gravity;
        EntityBuildPackage links;
        EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link));
        ZoneImportError error;
        EXPECT_TRUE(ImportPackageIntoPartition(this->Entities(), this->Schema, links, PersistentStoragePartition,
                                               ZoneStateScope{}, &error))
            << error.Message;
        Resolve();
        return link;
    }

    void Import(ZoneId zone, const EntityBuildPackage& package)
    {
        ZoneImportError error;
        ASSERT_TRUE(ImportZonePackage(this->Runtime, this->Schema, zone, package, LinkCrossingTest::kPlayed, &error))
            << error.Message;
        this->Runtime.FlushLifecycleRequests();
        (void)this->Runtime.BeginResidencyProcessing();
        this->Runtime.FinalizeResidencyProcessing();
        this->Active.Add(this->Runtime.FindZone(zone)->Partition);
    }
    void WallBehind(const Vec3d& door, const Quatf& facing)
    {
        constexpr float halfThickness = 0.25f;
        (void)this->Solid(Scene::At(door + facing.RotateVector(Vec3d::Backward()) * halfThickness, facing),
                          Vec3d(8.0f, 8.0f, halfThickness), std::nullopt);
    }
    void Resolve()
    {
        this->Entities().template GetResource<ResolvedLinks>().Update(this->Runtime);
        Traversal->ReconcileLocalCollision();
        Traversal->WatchApertures();
    }
    void SetParticipation(ZoneId zone, ZoneParticipation participation)
    {
        ASSERT_TRUE(this->Runtime.RequestParticipation(zone, participation));
        this->Runtime.FlushLifecycleRequests();
        (void)this->Runtime.BeginResidencyProcessing();
        this->Runtime.FinalizeResidencyProcessing();
        Resolve();
    }
    void CloseTheLink()
    {
        std::vector<EntityId> links;
        this->Entities().template ForEachComponent<WorldLink>(
            [&](EntityId entity, const WorldLink&) { links.push_back(entity); });
        for (const EntityId link : links)
            this->Entities().DestroyEntity(link);
        Resolve();
    }

    const ResolvedLink& Door(LinkId id = LinkCrossingTest::kDoor)
    {
        return *this->Reader().template GetResource<ResolvedLinks>().Find(id);
    }
    std::uint64_t Crossed() const { return Traversal->BodyStats().Crossed; }
    std::uint32_t Relocated(EntityId entity) { return RelocationSerialOf(this->Reader(), entity); }

    ResolvedLinksSystem LinkResolution;
    std::unique_ptr<LinkTraversalSystem> Traversal;
};
