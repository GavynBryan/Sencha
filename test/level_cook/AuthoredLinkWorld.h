#pragma once

// A template world that authors links, read from its .sworld and stood up with
// each brush as a static box: what the tests of those worlds share.

#include "../physics/LinkCrossingHost.h"
#include "../support/BenchRecorder.h"

#include "document/DocumentSerialization.h"
#include "document/LinkCook.h"
#include "document/WorldDocument.h"
#include "scene_source/Json5Convert.h"
#include "scene_source/Json5Parser.h"

#include <app/GeneratedRegistration.h>
#include <core/logging/LoggingProvider.h>
#include <math/geometry/3d/Aabb3d.h>
#include <world/ComponentRegistrar.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldLinkValidation.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldTopologyCook.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace AuthoredLinkWorldTest
{
    struct AuthoredLinkWorld
    {
        LoggingProvider Logging;
        WorldDocument World{ Logging };
        std::vector<AuthoredDockCookInput> Docks;
        std::vector<AuthoredLinkCookInput> Links;
        std::vector<AuthoredApertureCookInput> Apertures;
        std::vector<ZoneId> Zones;
        // Each authored brush's world box; these worlds turn no brush.
        std::vector<Aabb3d> Brushes;

        // `name`.sworld of the fps template, its one zone `name`.sscene.
        explicit AuthoredLinkWorld(const std::string& name)
        {
            const std::filesystem::path assets = std::filesystem::path(SENCHA_REPO_ROOT) / "templates/fps/assets";
            RegisterDocumentSerializers();
            ComponentRegistrar registrar(nullptr, &EditorSceneSerializers(), nullptr);
            RegisterGeneratedComponents(registrar);
            EXPECT_TRUE(World.LoadWorld((assets / (name + ".sworld")).string()));
            EXPECT_TRUE(World.CollectAuthoredTopology(Docks, Links));
            World.VisitOpenZones([&](ZoneId zone, EditorDocument& document, const auto&) {
                Zones.push_back(zone);
                CollectAuthoredApertures(document, zone, Apertures);
            });
            ReadBrushes(assets / "levels" / (name + ".sscene"));
        }

        void ReadBrushes(const std::filesystem::path& path)
        {
            std::ifstream file(path);
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            const std::optional<Json5Value> source = Json5Parse(text);
            ASSERT_TRUE(source.has_value()) << path;
            const JsonValue scene = Json5ToJson(*source);
            const auto vector = [](const JsonValue& value) {
                const auto& axes = value.AsArray();
                return Vec3d(static_cast<float>(axes[0].AsNumber()), static_cast<float>(axes[1].AsNumber()),
                             static_cast<float>(axes[2].AsNumber()));
            };
            const JsonValue& meshes = *scene.Find("brush_meshes");
            for (const JsonValue& entity : scene.Find("entities")->AsArray())
            {
                const JsonValue& components = *entity.Find("components");
                const JsonValue* brush = components.Find("brush");
                if (brush == nullptr)
                    continue;
                const Vec3d at = vector(*components.Find("Transform")->Find("local")->Find("position"));
                const std::string id = std::to_string(static_cast<int>(brush->Find("id")->AsNumber()));
                Aabb3d box = Aabb3d::Empty();
                for (const JsonValue& vertex : meshes.Find(id)->Find("vertices")->AsArray())
                    box.ExpandToInclude(at + vector(vertex));
                Brushes.push_back(box);
            }
            ASSERT_FALSE(Brushes.empty());
        }

        void AddAperturesTo(EntityBuildPackage& zone) const
        {
            for (const AuthoredApertureCookInput& aperture : Apertures)
            {
                const PackageEntityId entity = zone.CreateEntity();
                EXPECT_TRUE(zone.AddComponent<PersistentIdComponent>(entity, { aperture.Id }));
                EXPECT_TRUE(zone.SetPersistentId(entity, aperture.Id));
                EXPECT_TRUE(zone.AddComponent<LocalTransform>(entity, LocalTransform{ aperture.Transform }));
                EXPECT_TRUE(zone.AddComponent<LinkAperture>(entity, aperture.Aperture));
            }
        }

        void AddLinksTo(EntityBuildPackage& links) const
        {
            for (const AuthoredLinkCookInput& link : Links)
                EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link.Link));
        }

        void StandUpIn(LinkCrossingTest::LinkCrossingHost& host) const
        {
            for (const Aabb3d& brush : Brushes)
                (void)LinkCrossingTest::AddStaticBox(host.Physics, brush.HalfExtent(), brush.Center());
            EntityBuildPackage zone;
            AddAperturesTo(zone);
            host.Import(Zones.front(), zone);
            EntityBuildPackage links;
            AddLinksTo(links);
            host.ImportLinks(links);
        }

        void ExpectLinksValidate() const
        {
            for (const ContentRiskRecord& record :
                 ValidateAuthoredLinks(World.Manifest(), Docks, Links, Apertures, Zones, CharacterController{}.Height))
                ADD_FAILURE() << record.RuleId << ": " << record.Message;
        }
    };

    // Times every link's local collision build at once, the figures the cost table of
    // docs/physics/local-collision.md quotes, as `world`.* in the JSON at `out`. They mean
    // something only from an optimized build.
    inline void RecordLocalCollisionBuilds(const std::string& world, const std::filesystem::path& out, int repetitions)
    {
        const AuthoredLinkWorld authored(world);
        LinkCrossingTest::LinkCrossingHost host;
        authored.StandUpIn(host);
        const Aabb3d everywhere(Vec3d(-1.0e4f, -1.0e4f, -1.0e4f), Vec3d(1.0e4f, 1.0e4f, 1.0e4f));
        Bench::Recorder recorder;
        std::vector<double> milliseconds;
        for (int rep = 0; rep < repetitions; ++rep)
        {
            host.Sets.MarkStale(everywhere);
            const auto start = Bench::Clock::now();
            const std::span<const LocalCollisionSets::BuildOutcome> built = host.Sets.BuildPending();
            milliseconds.push_back(Bench::MillisecondsSince(start));
            ASSERT_EQ(built.size(), authored.Links.size());
            for (std::size_t index = 0; index < built.size(); ++index)
            {
                ASSERT_TRUE(built[index].Built) << "a benchmark that dropped work is a failed run";
                if (rep == 0)
                    recorder.Record(world + ".link_" + std::to_string(index) + ".triangles", "count",
                                    static_cast<double>(built[index].Triangles));
            }
        }
        recorder.Record(world + ".every_link.build_median", "ms", Bench::Median(milliseconds));
        recorder.Record(world + ".every_link.build_max", "ms", *std::ranges::max_element(milliseconds));
        EXPECT_TRUE(recorder.WriteJson(out));
        EXPECT_TRUE(recorder.WriteCsv(std::filesystem::path(out).replace_extension(".csv")));
    }
}
