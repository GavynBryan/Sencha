#pragma once

// Two zones joined by world links, resolved the way a running world resolves
// them, and resolved-link records made directly from two aperture poses for the
// pure consumers of a link.

#include <ecs/WorldComponentSchema.h>
#include <math/Angle.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZonePackageImporter.h>
#include <zone_rules/EngineZoneRules.h>

#include <gtest/gtest.h>

#include <initializer_list>
#include <vector>

namespace linked_zones
{
    inline constexpr ZoneParticipation kPlayed{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };

    inline Transform3f At(const Vec3d& position, float yawDegrees = 0.0f)
    {
        return Transform3f{ position, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees)), Vec3d::One() };
    }

    // A link's record as resolution builds it, from two aperture poses.
    inline ResolvedLink MakeResolvedLink(LinkId id, const Transform3f& a, const Transform3f& b,
                                         Vec2d half = Vec2d{ 1.0f, 2.0f },
                                         std::uint32_t directions = DockDirectionBoth)
    {
        ResolvedLink link;
        link.Id = id;
        link.FrameA = MakeApertureFrame(a, half);
        link.FrameB = MakeApertureFrame(b, half);
        link.AToB = ApertureMapping(link.FrameA, link.FrameB);
        link.BToA = InverseRigidMapping(link.AToB);
        link.Directions = directions;
        link.Upright = KeepsWorldUp(link.AToB.Rotation);
        link.ParticipationA = kPlayed;
        link.ParticipationB = kPlayed;
        return link;
    }

    inline WorldComponentSchema EngineSchema()
    {
        WorldComponentSchema schema;
        ComponentSerializerRegistry serializers;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    struct AuthoredAperture
    {
        PersistentEntityId Id;
        Transform3f Pose;
        Vec2d Half{ 1.0f, 2.0f };
    };

    inline EntityBuildPackage ZoneWith(std::initializer_list<AuthoredAperture> apertures)
    {
        EntityBuildPackage package;
        for (const AuthoredAperture& aperture : apertures)
        {
            const PackageEntityId entity = package.CreateEntity();
            EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { aperture.Id }));
            EXPECT_TRUE(package.SetPersistentId(entity, aperture.Id));
            EXPECT_TRUE(package.AddComponent<LocalTransform>(entity, LocalTransform{ aperture.Pose }));
            EXPECT_TRUE(package.AddComponent<LinkAperture>(entity, LinkAperture{ aperture.Half }));
        }
        return package;
    }

    inline WorldLink Link(LinkId id, ZoneId zoneA, PersistentEntityId a, ZoneId zoneB, PersistentEntityId b,
                          std::uint32_t directions = DockDirectionBoth)
    {
        WorldLink link;
        link.Id = id;
        link.ZoneA = zoneA;
        link.ZoneB = zoneB;
        link.EndpointA.Target = a;
        link.EndpointB.Target = b;
        link.Directions = directions;
        return link;
    }

    inline void FinishResidency(RuntimeWorld& runtime)
    {
        runtime.FlushLifecycleRequests();
        (void)runtime.BeginResidencyProcessing();
        runtime.FinalizeResidencyProcessing();
    }

    inline void ImportPlayedZone(RuntimeWorld& runtime, const WorldComponentSchema& schema, ZoneId zone,
                                 const EntityBuildPackage& package)
    {
        ZoneImportError error;
        ASSERT_TRUE(ImportZonePackage(runtime, schema, zone, package, kPlayed, &error)) << error.Message;
        FinishResidency(runtime);
    }

    inline void AuthorLinks(RuntimeWorld& runtime, const WorldComponentSchema& schema,
                            std::initializer_list<WorldLink> links)
    {
        EntityBuildPackage package;
        for (const WorldLink& link : links)
            EXPECT_TRUE(package.AddComponent<WorldLink>(package.CreateEntity(), link));
        ZoneImportError error;
        ASSERT_TRUE(ImportPackageIntoPartition(runtime.Entities(), schema, package, PersistentStoragePartition,
                                               ZoneStateScope{}, &error))
            << error.Message;
    }

    // A runtime world with zones imported and links authored in its persistent
    // partition; Resolve brings the World's ResolvedLinks up to date.
    struct LinkedZones
    {
        LinkedZones()
            : Schema(EngineSchema())
            , Runtime(Schema)
        {
            if (!Entities().HasResource<ResolvedLinks>())
                Entities().AddResource<ResolvedLinks>();
            RegisterEngineZoneRules(Entities());
        }

        World& Entities() { return Runtime.Entities(); }
        const ResolvedLinks& Links() { return Entities().GetResource<ResolvedLinks>(); }

        void Import(ZoneId zone, const EntityBuildPackage& package)
        {
            ImportPlayedZone(Runtime, Schema, zone, package);
        }

        // Takes effect for links at the next Resolve.
        void Participate(ZoneId zone, ZoneParticipation participation)
        {
            ASSERT_TRUE(Runtime.RequestParticipation(zone, participation));
            FinishResidency();
        }

        void FinishResidency() { linked_zones::FinishResidency(Runtime); }

        void Author(std::initializer_list<WorldLink> links) { AuthorLinks(Runtime, Schema, links); }

        void Resolve()
        {
            Entities().GetResource<ResolvedLinks>().Update(Runtime);
            Entities().AdvanceFrame();
        }

        StoragePartitionId PartitionOf(ZoneId zone) { return Runtime.FindZone(zone)->Partition; }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
    };
}
