// The instance projection: placement records expand into derived live
// entities on load, live edits fold back into the records on save, and the
// two directions agree -- what a fresh document loads from a saved text is
// what the editing session meant.

#include "cook/DocumentCook.h"
#include "../level_cook/CookedSmapReaders.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/SceneInstanceCommands.h"
#include "cook/LinkCook.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/logging/LoggingProvider.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>
#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <cstring>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    class SceneProjectionTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_projection_"
                   + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root / "props");

            // The door prop: a brush body with a light beneath it, authored
            // through a real document so the source is exactly what an editor
            // writes, sidecar included.
            EditorDocument door(Logging);
            const EntityId body = door.GetScene().CreateBrush(Vec3d{ 0, 1, 0 });
            const EntityId light = door.GetScene().CreateEntity(Vec3d{ 0, 2, 0 });
            PointLightComponent lamp{};
            lamp.Intensity = 5.0f;
            lamp.Range = 3.0f;
            door.GetScene().GetRegistry().Components.AddComponent(light, lamp);
            ASSERT_TRUE(door.GetScene().SetParent(light, body));
            ASSERT_TRUE(door.SaveAs((Root / "props/door.sscene").generic_string()));

            BodyId = IdOf(door, body);
            LightId = IdOf(door, light);
        }

        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        [[nodiscard]] static PersistentEntityId IdOf(const EditorDocument& doc,
                                                     EntityId entity)
        {
            const auto* id =
                doc.GetRegistry().Components.TryGet<PersistentIdComponent>(entity);
            return id != nullptr ? id->Id : PersistentEntityId{};
        }

        [[nodiscard]] static EntityId FindById(const EditorDocument& doc,
                                               PersistentEntityId id)
        {
            for (EntityId entity : doc.GetScene().GetAllEntities())
                if (IdOf(doc, entity) == id)
                    return entity;
            return {};
        }

        // A host scene text placing the door once at x = 5 with recorded ids.
        [[nodiscard]] std::string HostText() const
        {
            return std::string(R"({
  format_version: 3,
  entities: [ { id: '00000000000000aa',
      components: { Transform: { local: { position: [0, 0, 0],
                                          rotation: [0, 0, 0, 1],
                                          scale: [1, 1, 1] } } } } ],
  instances: [
    { id: '00000000000000f0', parent: '00000000000000aa',
      source: 'asset://props/door.sscene',
      transform: { position: [5, 0, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] },
      entity_ids: { ')")
                + PersistentEntityIdToString(BodyId) + R"(': '0000000000000201',
                    ')" + PersistentEntityIdToString(LightId)
                + R"(': '0000000000000202' } },
  ],
})";
        }

        [[nodiscard]] EditorDocument LoadHost(std::string_view text)
        {
            EditorDocument host(Logging);
            host.SetContentRoots({ Root });
            EXPECT_TRUE(host.LoadFromSceneText(text));
            return host;
        }

        LoggingProvider Logging;
        fs::path Root;
        PersistentEntityId BodyId;
        PersistentEntityId LightId;
    };

    TEST_F(SceneProjectionTest, LoadExpandsThePlacementUnderItsRoot)
    {
        EditorDocument host = LoadHost(HostText());
        EXPECT_TRUE(host.GetProjectionDiagnostics().Clean());
        ASSERT_EQ(host.GetScene().GetEntityCount(), 4u); // local + root + body + light

        const EntityId root = FindById(host, PersistentEntityId{ 0xf0 });
        const EntityId body = FindById(host, PersistentEntityId{ 0x201 });
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        ASSERT_TRUE(root.IsValid());
        ASSERT_TRUE(body.IsValid());
        ASSERT_TRUE(light.IsValid());

        // Parentage: local <- root <- body <- light; placement on the root.
        EXPECT_EQ(host.GetScene().GetParent(root),
                  FindById(host, PersistentEntityId{ 0xaa }));
        EXPECT_EQ(host.GetScene().GetParent(body), root);
        EXPECT_EQ(host.GetScene().GetParent(light), body);
        EXPECT_EQ(host.GetScene().TryGetLocalTransform(root)->Position.X, 5.0f);

        // The brush body's geometry was copied into this document's sidecar.
        EXPECT_NE(host.GetScene().TryGetBrushMesh(body), nullptr);

        // Composition: the light sits at the placement plus its source locals.
        host.GetScene().RefreshDerivedTransforms();
        EXPECT_NEAR(host.GetScene().TryGetWorldTransform(light)->Position.X,
                    5.0f, 1.0e-4f);
        EXPECT_NEAR(host.GetScene().TryGetWorldTransform(light)->Position.Y,
                    3.0f, 1.0e-4f);
    }

    TEST_F(SceneProjectionTest, ProjectedEntitiesStayOutOfTheSavedEntityList)
    {
        EditorDocument host = LoadHost(HostText());
        const std::string saved = host.ToSceneText();
        // One local record; the expanded entities live in the instance record.
        EXPECT_NE(saved.find("00000000000000aa"), std::string::npos);
        EXPECT_EQ(saved.find("Body"), std::string::npos);
        EXPECT_NE(saved.find("instances"), std::string::npos);

        // And the trip is stable: a fresh load of the save saves identically.
        EditorDocument again = LoadHost(saved);
        EXPECT_EQ(again.ToSceneText(), saved);
    }

    TEST_F(SceneProjectionTest, MovingTheRootBecomesThePlacement)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId root = FindById(host, PersistentEntityId{ 0xf0 });
        Transform3f moved = *host.GetScene().TryGetLocalTransform(root);
        moved.Position = Vec3d{ 8.0f, 1.0f, 0.0f };
        host.GetScene().SetTransform(root, moved);

        EditorDocument reloaded = LoadHost(host.ToSceneText());
        const EntityId again = FindById(reloaded, PersistentEntityId{ 0xf0 });
        EXPECT_EQ(reloaded.GetScene().TryGetLocalTransform(again)->Position.X, 8.0f);
    }

    TEST_F(SceneProjectionTest, MemberEditBecomesASparsePatch)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        auto* lamp = host.GetScene().GetRegistry()
                         .Components.TryGet<PointLightComponent>(light);
        ASSERT_NE(lamp, nullptr);
        lamp->Intensity = 40.0f;

        const std::string saved = host.ToSceneText();
        // Sparse: intensity travels, untouched range does not.
        EXPECT_NE(saved.find("intensity"), std::string::npos);
        EXPECT_EQ(saved.find("range"), std::string::npos) << saved;

        EditorDocument reloaded = LoadHost(saved);
        const EntityId again = FindById(reloaded, PersistentEntityId{ 0x202 });
        const auto* applied = reloaded.GetScene().GetRegistry()
                                  .Components.TryGet<PointLightComponent>(again);
        ASSERT_NE(applied, nullptr);
        EXPECT_EQ(applied->Intensity, 40.0f);
        EXPECT_EQ(applied->Range, 3.0f); // the source's value, untouched
    }

    // A saved override has to survive a session that merely opens the document
    // and saves it again. The harvest rebuilds a projected path's records from
    // the live entities, so an override the load applied must still be read
    // back out of them rather than dropped as "nothing changed this session".
    TEST_F(SceneProjectionTest, ASavedOverrideSurvivesAnEditlessRoundTrip)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        auto* lamp = host.GetScene().GetRegistry()
                         .Components.TryGet<PointLightComponent>(light);
        ASSERT_NE(lamp, nullptr);
        lamp->Intensity = 40.0f;
        const std::string first = host.ToSceneText();
        ASSERT_NE(first.find("intensity"), std::string::npos);

        // Open it again and save without touching anything.
        EditorDocument reopened = LoadHost(first);
        const std::string second = reopened.ToSceneText();
        EXPECT_NE(second.find("intensity"), std::string::npos)
            << "the override was dropped by an editless save\n" << second;
        EXPECT_EQ(second, first);

        // And the value is still applied after that second trip.
        EditorDocument third = LoadHost(second);
        const auto* applied = third.GetScene().GetRegistry()
                                  .Components.TryGet<PointLightComponent>(
                                      FindById(third, PersistentEntityId{ 0x202 }));
        ASSERT_NE(applied, nullptr);
        EXPECT_EQ(applied->Intensity, 40.0f);
    }

    // Because the baseline is what the SOURCE says, putting a value back to it
    // leaves nothing to record. That is what makes an override resettable by
    // editing, and what keeps a record from accreting no-op patches.
    TEST_F(SceneProjectionTest, EditingAValueBackToItsSourceClearsTheOverride)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        auto* lamp = host.GetScene().GetRegistry()
                         .Components.TryGet<PointLightComponent>(light);
        ASSERT_NE(lamp, nullptr);
        const float sourceIntensity = lamp->Intensity;
        lamp->Intensity = 40.0f;
        ASSERT_NE(host.ToSceneText().find("intensity"), std::string::npos);

        // Reopen so the override arrives from the record rather than the live
        // edit, then put the value back where the source had it.
        EditorDocument reopened = LoadHost(host.ToSceneText());
        auto* reloaded = reopened.GetScene().GetRegistry()
                             .Components.TryGet<PointLightComponent>(
                                 FindById(reopened, PersistentEntityId{ 0x202 }));
        ASSERT_NE(reloaded, nullptr);
        ASSERT_EQ(reloaded->Intensity, 40.0f);
        reloaded->Intensity = sourceIntensity;

        const std::string saved = reopened.ToSceneText();
        EXPECT_EQ(saved.find("intensity"), std::string::npos)
            << "a value back at its source is not an override\n" << saved;
    }

    // §3: saving a source re-projects dependents, keeping their overrides and
    // their selection. The rewrite happens within the same second as the
    // first parse on purpose -- the timestamp cannot be trusted to move, so
    // the explicit invalidation is what this exercises.
    TEST_F(SceneProjectionTest, ASavedSourceReprojectsADependentInPlace)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        auto* lamp = host.GetScene().GetRegistry()
                         .Components.TryGet<PointLightComponent>(light);
        ASSERT_NE(lamp, nullptr);
        ASSERT_EQ(lamp->Range, 3.0f); // the source's value
        lamp->Intensity = 40.0f;      // a live override, must survive

        SelectionContext context;
        SelectionService selection(context);
        selection.BindDocument(&host.GetScene().GetRegistry().Components);
        host.SetHandleObserver([&selection]
                                   { selection.RetargetToDocument(); });
        selection.ApplySelection(SelectableRef::EntitySelection(
            host.GetScene().GetRegistry().Id, light));

        // The source changes on disk: the same entities and ids, a wider
        // range. Rewriting the saved text in place keeps the placement's
        // recorded entity ids valid (a rename is out of scope here).
        {
            const fs::path doorPath = Root / "props/door.sscene";
            std::ifstream in(doorPath);
            std::string text((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
            const std::string was = "range: 3";
            const std::size_t at = text.find(was);
            ASSERT_NE(at, std::string::npos) << text;
            text.replace(at, was.size(), "range: 9");
            std::ofstream(doorPath, std::ios::trunc) << text;
        }

        ASSERT_TRUE(host.DependsOnSource("asset://props/door.sscene"));
        const std::string unrelated[] = { std::string("asset://props/other.sscene") };
        EXPECT_FALSE(host.ReloadDependentSources(unrelated));

        const std::string saved[] = { std::string("asset://props/door.sscene") };
        ASSERT_TRUE(host.ReloadDependentSources(saved));

        const EntityId reprojected = FindById(host, PersistentEntityId{ 0x202 });
        ASSERT_TRUE(reprojected.IsValid());
        const auto* applied = host.GetScene().GetRegistry()
                                  .Components.TryGet<PointLightComponent>(
                                      reprojected);
        ASSERT_NE(applied, nullptr);
        EXPECT_EQ(applied->Range, 9.0f)      << "the saved source's new value";
        EXPECT_EQ(applied->Intensity, 40.0f) << "the live override, retained";

        // And the selection followed the entity through the rebuild.
        EXPECT_EQ(selection.GetPrimarySelection().Entity, reprojected);
    }

    // The inspector's reset path in miniature: the baseline bytes ARE the
    // source's values, and writing them over the live component erases the
    // override on the next save. This is the byte-level contract the badge
    // and the Reset menu stand on.
    TEST_F(SceneProjectionTest, BaselineBytesResetAMemberToItsSource)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        World& world = host.GetScene().GetRegistry().Components;
        auto* lamp = world.TryGet<PointLightComponent>(light);
        ASSERT_NE(lamp, nullptr);
        lamp->Intensity = 40.0f;

        IComponentSerializer* serializer =
            EditorSceneSerializers().FindByJsonKey("PointLight");
        ASSERT_NE(serializer, nullptr);
        std::vector<std::byte> baseline;
        ASSERT_TRUE(host.ReadBaselineComponent(light, *serializer, [&](std::span<const std::byte> bytes) {
            baseline.assign(bytes.begin(), bytes.end());
        }));
        ASSERT_EQ(baseline.size(), sizeof(PointLightComponent));

        // The baseline is the source, not the overridden live state.
        const auto* asComponent =
            reinterpret_cast<const PointLightComponent*>(baseline.data());
        EXPECT_EQ(asComponent->Intensity, 5.0f);
        EXPECT_EQ(asComponent->Range, 3.0f);

        // Reset = write the baseline back; the override is gone from the save.
        std::memcpy(world.GetComponentRaw(
                        light, world.GetComponentIdByType(serializer->TypeId())),
                    baseline.data(), baseline.size());
        EXPECT_EQ(host.ToSceneText().find("intensity"), std::string::npos);

        // Non-members have no baseline to reset to.
        const EntityId local = FindById(host, PersistentEntityId{ 0xaa });
        EXPECT_EQ(host.ProjectionBaselineOf(local), nullptr);
    }

    // The harvest walks the projection map; its append order is the saved
    // file's block order. The contract is sorted projected-path order --
    // bucket order would reshuffle override blocks whenever the map rehashes.
    // Eight members give bucket order essentially no chance to coincide.
    TEST_F(SceneProjectionTest, OverrideBlocksSaveInPathOrderAndRoundTripStable)
    {
        // A prop wide enough to expose iteration order: eight lit entities.
        EditorDocument prop(Logging);
        std::vector<PersistentEntityId> innerIds;
        for (int i = 0; i < 8; ++i)
        {
            const EntityId entity =
                prop.GetScene().CreateEntity(Vec3d{ 0, float(i), 0 });
            PointLightComponent lamp{};
            lamp.Intensity = 5.0f;
            prop.GetScene().GetRegistry().Components.AddComponent(entity, lamp);
            innerIds.push_back(IdOf(prop, entity));
        }
        ASSERT_TRUE(prop.SaveAs((Root / "props/panel.sscene").generic_string()));

        EditorDocument host(Logging);
        host.SetContentRoots({ Root });
        const SceneInstanceId placed =
            host.PlaceSceneInstance("asset://props/panel.sscene",
                                    Transform3f::Identity(), {}, nullptr);
        ASSERT_TRUE(placed.IsValid());
        World& world = host.GetScene().GetRegistry().Components;
        for (EntityId entity : host.GetScene().GetAllEntities())
            if (auto* lamp = world.TryGet<PointLightComponent>(entity))
                lamp->Intensity = 40.0f;

        // Every patch block key, in file order, must be numerically sorted.
        const std::string first = host.ToSceneText();
        const std::size_t patchBlock = first.find("patch:");
        ASSERT_NE(patchBlock, std::string::npos);
        std::vector<std::string> sortedKeys;
        for (const PersistentEntityId inner : innerIds)
            sortedKeys.push_back(PersistentEntityIdToString(inner));
        std::sort(sortedKeys.begin(), sortedKeys.end());
        std::size_t cursor = patchBlock;
        for (const std::string& key : sortedKeys)
        {
            const std::size_t at = first.find("\"" + key + "\"", cursor);
            ASSERT_NE(at, std::string::npos) << key;
            cursor = at;
        }

        // A reload rebuilds the projection map in a different insertion order;
        // the saved text must not care.
        EditorDocument reloaded(Logging);
        reloaded.SetContentRoots({ Root });
        ASSERT_TRUE(reloaded.LoadFromSceneText(first));
        EXPECT_EQ(reloaded.ToSceneText(), first);
    }

    TEST_F(SceneProjectionTest, DeletingAMemberBecomesSuppression)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        host.GetScene().DestroyEntity(light);

        EditorDocument reloaded = LoadHost(host.ToSceneText());
        EXPECT_FALSE(FindById(reloaded, PersistentEntityId{ 0x202 }).IsValid());
        EXPECT_TRUE(FindById(reloaded, PersistentEntityId{ 0x201 }).IsValid());
        EXPECT_TRUE(reloaded.GetProjectionDiagnostics().Clean());

        // The suppression survives a further clean save (the entity is not in
        // the projection any more, and the record must not forget it).
        EditorDocument third = LoadHost(reloaded.ToSceneText());
        EXPECT_FALSE(FindById(third, PersistentEntityId{ 0x202 }).IsValid());
    }

    TEST_F(SceneProjectionTest, AnEntityAddedBeneathAMemberBecomesARecord)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId body = FindById(host, PersistentEntityId{ 0x201 });
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, body));
        const PersistentEntityId triggerId = IdOf(host, trigger);

        const std::string saved = host.ToSceneText();
        EXPECT_NE(saved.find("add_entities"), std::string::npos);

        EditorDocument reloaded = LoadHost(saved);
        const EntityId again = FindById(reloaded, triggerId);
        ASSERT_TRUE(again.IsValid());
        EXPECT_EQ(reloaded.GetScene().GetParent(again),
                  FindById(reloaded, PersistentEntityId{ 0x201 }));

        // And it keeps its record across another round trip.
        EditorDocument third = LoadHost(reloaded.ToSceneText());
        EXPECT_TRUE(FindById(third, triggerId).IsValid());
    }

    TEST_F(SceneProjectionTest, AnEntityAddedBeneathAMemberIsStillOneAfterAnotherPrefabIsPlaced)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0x201 })));
        const PersistentEntityId triggerId = IdOf(host, trigger);
        const std::uint32_t before = host.GetScene().GetEntityCount();

        ASSERT_TRUE(host.PlaceSceneInstance("asset://props/door.sscene", Transform3f::Identity(), {}).IsValid());
        EXPECT_EQ(host.GetScene().GetEntityCount(), before + 3u) << "a root, a body and a light";
        const EntityId again = FindById(host, triggerId);
        EXPECT_EQ(host.GetScene().GetParent(again), FindById(host, PersistentEntityId{ 0x201 }));
        EXPECT_EQ(host.GetScene().TryGetLocalTransform(again)->Position, Vec3d(0, 0, 1));
    }

    TEST_F(SceneProjectionTest, WhatIsAddedBeneathAnAddedEntityKeepsItsPlace)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0x201 })));
        const EntityId lamp = host.GetScene().CreateEntity(Vec3d{ 0, 1, 0 });
        ASSERT_TRUE(host.GetScene().SetParent(lamp, trigger));
        const PersistentEntityId lampId = IdOf(host, lamp);

        EditorDocument reloaded = LoadHost(host.ToSceneText());
        ASSERT_TRUE(host.PlaceSceneInstance("asset://props/door.sscene", Transform3f::Identity(), {}).IsValid());
        for (const EditorDocument* document : { &host, &reloaded })
        {
            const EntityId again = FindById(*document, lampId);
            EXPECT_EQ(document->GetScene().GetParent(again), FindById(*document, PersistentEntityId{ 0x201 }));
            EXPECT_EQ(document->GetScene().TryGetLocalTransform(again)->Position, Vec3d(0, 1, 1));
        }
    }

    TEST_F(SceneProjectionTest, AnAddedEntityIsWrittenOnceWhileItsPrefabCannotBeRead)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0x201 })));
        const PersistentEntityId triggerId = IdOf(host, trigger);

        fs::rename(Root / "props/door.sscene", Root / "props/door.away");
        const std::vector<std::string> door{ "asset://props/door.sscene" };
        ASSERT_TRUE(host.ReloadDependentSources(door));
        ASSERT_FALSE(host.GetProjectionDiagnostics().Clean());
        const std::string saved = host.ToSceneText();

        fs::rename(Root / "props/door.away", Root / "props/door.sscene");
        ASSERT_TRUE(host.ReloadDependentSources(door));
        EditorDocument reloaded = LoadHost(saved);
        for (const EditorDocument* document : { &host, &reloaded })
        {
            const EntityId again = FindById(*document, triggerId);
            EXPECT_EQ(document->GetScene().GetParent(again), FindById(*document, PersistentEntityId{ 0x201 }));
            EXPECT_EQ(document->GetScene().TryGetLocalTransform(again)->Position, Vec3d(0, 0, 1));
        }
    }

    TEST_F(SceneProjectionTest, WhatIsAddedBeneathAnAddedEntityStaysPutWhileItsPrefabComesAndGoes)
    {
        EditorDocument first = LoadHost(HostText());
        const EntityId trigger = first.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(first.GetScene().SetParent(trigger, FindById(first, PersistentEntityId{ 0x201 })));
        const PersistentEntityId triggerId = IdOf(first, trigger);
        EditorDocument host = LoadHost(first.ToSceneText());
        const EntityId lamp = host.GetScene().CreateEntity(Vec3d{ 0, 1, 0 });
        ASSERT_TRUE(host.GetScene().SetParent(lamp, FindById(host, triggerId)));
        const PersistentEntityId lampId = IdOf(host, lamp);

        const std::vector<std::string> door{ "asset://props/door.sscene" };
        for (int round = 0; round < 2; ++round)
        {
            fs::rename(Root / "props/door.sscene", Root / "props/door.away");
            ASSERT_TRUE(host.ReloadDependentSources(door));
            fs::rename(Root / "props/door.away", Root / "props/door.sscene");
            ASSERT_TRUE(host.ReloadDependentSources(door));
        }
        ASSERT_TRUE(host.GetProjectionDiagnostics().Clean()) << "its parent is one the source has";
        const EntityId again = FindById(host, lampId);
        EXPECT_EQ(host.GetScene().GetParent(again), FindById(host, PersistentEntityId{ 0x201 }));
        EXPECT_EQ(host.GetScene().TryGetLocalTransform(again)->Position, Vec3d(0, 1, 1));
    }

    TEST_F(SceneProjectionTest, AnAddedEntityIsWrittenOnceHoweverOftenItIsSavedAndGoesWhenDeleted)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0x201 })));
        const PersistentEntityId triggerId = IdOf(host, trigger);
        const std::string once = host.ToSceneText();
        EXPECT_EQ(host.ToSceneText(), once);
        EXPECT_TRUE(FindById(LoadHost(once), triggerId).IsValid());

        host.GetScene().DestroySubtree(trigger);
        EXPECT_FALSE(FindById(LoadHost(host.ToSceneText()), triggerId).IsValid());
    }

    TEST_F(SceneProjectionTest, AnAddedEntityMadeAgainWhileItsPrefabCannotBeReadIsWrittenOnce)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0x201 })));
        const PersistentEntityId triggerId = IdOf(host, trigger);
        const EntitySnapshot made = host.CaptureEntity(trigger);
        fs::rename(Root / "props/door.sscene", Root / "props/door.away");
        const std::vector<std::string> door{ "asset://props/door.sscene" };
        ASSERT_TRUE(host.ReloadDependentSources(door));
        ASSERT_FALSE(FindById(host, triggerId).IsValid());
        ASSERT_TRUE(host.RestoreEntity(made).IsValid());
        const std::string saved = host.ToSceneText();
        fs::rename(Root / "props/door.away", Root / "props/door.sscene");
        EXPECT_TRUE(FindById(LoadHost(saved), triggerId).IsValid());
    }

    TEST_F(SceneProjectionTest, AnAddedEntityTakenOutOfItsPlacementIsTheDocumentsOwnAgain)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId trigger = host.GetScene().CreateEntity(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0x201 })));
        const PersistentEntityId triggerId = IdOf(host, trigger);
        (void)host.ToSceneText();
        EXPECT_FALSE(host.IsSourced(trigger)) << "it may be moved out: this scene made it";
        ASSERT_TRUE(host.GetScene().SetParent(trigger, FindById(host, PersistentEntityId{ 0xaa })));
        const std::string saved = host.ToSceneText();
        EXPECT_EQ(saved.find("add_entities"), std::string::npos);
        const EditorDocument reloaded = LoadHost(saved);
        EXPECT_EQ(reloaded.GetScene().GetParent(FindById(reloaded, triggerId)), FindById(reloaded, PersistentEntityId{ 0xaa }));
    }

    TEST_F(SceneProjectionTest, ABrushAddedToAPlacementStaysWhileTheSceneIsOpen)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId step = host.GetScene().CreateBrush(Vec3d{ 0, 0, 1 });
        ASSERT_TRUE(host.GetScene().SetParent(step, FindById(host, PersistentEntityId{ 0x201 })));
        const PersistentEntityId stepId = IdOf(host, step);
        const auto hasItsBrush = [&] {
            const BrushComponent* brush = host.GetScene().TryGetBrush(FindById(host, stepId));
            return brush != nullptr && host.GetScene().GetBrushMeshStore().FindRecord(brush->Id) != nullptr;
        };
        for (int round = 0; round < 2; ++round)
            ASSERT_TRUE(host.PlaceSceneInstance("asset://props/door.sscene", Transform3f::Identity(), {}).IsValid());
        EXPECT_TRUE(hasItsBrush());

        BreakSceneInstanceCommand sever(SceneInstanceId{ 0xf0 }, host);
        sever.Execute();
        EXPECT_TRUE(hasItsBrush());
        sever.Undo();
        EXPECT_TRUE(hasItsBrush());
    }

    TEST_F(SceneProjectionTest, DeletingTheRootDeletesThePlacement)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId root = FindById(host, PersistentEntityId{ 0xf0 });
        host.GetScene().DestroySubtree(root);

        const std::string saved = host.ToSceneText();
        EXPECT_EQ(saved.find("instances"), std::string::npos) << saved;

        EditorDocument reloaded = LoadHost(saved);
        EXPECT_EQ(reloaded.GetScene().GetEntityCount(), 1u); // the local alone
    }

    TEST_F(SceneProjectionTest, ASourceThatGrewReportsAndMintsMissingIds)
    {
        // The door gains a handle after the placement was recorded.
        {
            EditorDocument door(Logging);
            door.SetContentRoots({ Root });
            ASSERT_TRUE(door.Load((Root / "props/door.sscene").generic_string()));
            const EntityId handle = door.GetScene().CreateEntity(Vec3d{ 1, 1, 0 });
            ASSERT_TRUE(door.GetScene().SetParent(
                handle, FindById(door, BodyId)));
            ASSERT_TRUE(door.Save());
        }

        EditorDocument host(Logging);
        host.SetContentRoots({ Root });
        ASSERT_TRUE(host.LoadFromSceneText(HostText()));
        ASSERT_EQ(host.GetProjectionDiagnostics().MissingIds.size(), 1u);
        EXPECT_FALSE(host.IsDirty()) << "a load must not mint";

        // The cook refuses the unresolved projection outright.
        std::string cookError;
        EXPECT_FALSE(CollectLevelCookInput(host, Root, Logging, nullptr, {}, &cookError)
                         .has_value());
        EXPECT_NE(cookError.find("missing id"), std::string::npos) << cookError;

        // Minting is the authoring act that resolves it.
        host.MintMissingInstanceIds();
        EXPECT_TRUE(host.GetProjectionDiagnostics().Clean());
        EXPECT_TRUE(host.IsDirty());
        EXPECT_EQ(host.GetScene().GetEntityCount(), 5u); // handle projected too

        const std::string minted = host.ToSceneText();
        EditorDocument reloaded = LoadHost(minted);
        EXPECT_TRUE(reloaded.GetProjectionDiagnostics().Clean());
        EXPECT_EQ(reloaded.GetScene().GetEntityCount(), 5u) << minted;
    }
} // namespace

#include "document/commands/ReparentEntitiesCommand.h"
#include "document/placement/PlacementCommand.h"

namespace
{
    class SceneInstanceCommandTest : public SceneProjectionTest
    {
    protected:
        // Placed as the editor places it, and executed.
        [[nodiscard]] std::unique_ptr<ICommand> Place(std::string source, const Transform3f& placement,
                                                      EditorDocument& host)
        {
            const PendingPlacement pending{
                .Subject = { .What = PlacementSubject::Kind::SceneSource, .Key = std::move(source) },
                .Placement = placement
            };
            std::unique_ptr<ICommand> command = MakePlacementCommand(pending, host, Selection);
            if (command != nullptr)
                command->Execute();
            return command;
        }

        SelectionContext Context;
        SelectionService Selection{ Context };
    };

    TEST_F(SceneInstanceCommandTest, PlacementMintsOnceAndHoldsIdsAcrossUndoRedo)
    {
        EditorDocument host(Logging);
        host.SetContentRoots({ Root });

        Transform3f placement = Transform3f::Identity();
        placement.Position = Vec3d{ 4.0f, 0.0f, 0.0f };
        const std::unique_ptr<ICommand> command = Place("asset://props/door.sscene", placement, host);
        ASSERT_NE(command, nullptr);
        ASSERT_EQ(host.GetScene().GetEntityCount(), 3u); // root + body + light
        EXPECT_TRUE(host.IsDirty());

        // The root landed selected, and identity is recorded, not re-derived.
        const SelectableRef primary = Selection.GetPrimarySelection();
        ASSERT_TRUE(primary.IsValid());
        const PersistentEntityId rootId = IdOf(host, primary.Entity);
        EXPECT_TRUE(host.IsSceneInstanceRoot(primary.Entity));

        command->Undo();
        EXPECT_EQ(host.GetScene().GetEntityCount(), 0u);

        command->Execute(); // redo
        ASSERT_EQ(host.GetScene().GetEntityCount(), 3u);
        EXPECT_TRUE(FindById(host, rootId).IsValid())
            << "redo must restore the same minted identity";

        // The round trip carries the placement.
        EditorDocument reloaded(Logging);
        reloaded.SetContentRoots({ Root });
        ASSERT_TRUE(reloaded.LoadFromSceneText(host.ToSceneText()));
        EXPECT_TRUE(FindById(reloaded, rootId).IsValid());
        EXPECT_EQ(reloaded.GetScene().GetEntityCount(), 3u);
    }

    // A projection rebuild destroys every expanded entity and recreates it, so
    // a selection holding raw handles goes dead under the user. Identity is
    // what survives; the handle is re-resolved from it.
    TEST_F(SceneInstanceCommandTest, SelectionFollowsEntitiesThroughARebuild)
    {
        EditorDocument host(Logging);
        host.SetContentRoots({ Root });
        // The workspace's wiring, reproduced: identity source plus the
        // rebuild announcement that drives the retarget.
        Selection.BindDocument(&host.GetScene().GetRegistry().Components);
        host.SetHandleObserver([this] { Selection.RetargetToDocument(); });

        const std::unique_ptr<ICommand> place = Place("asset://props/door.sscene", Transform3f::Identity(), host);
        ASSERT_NE(place, nullptr);

        // Select the light the placement contributed: a projected member, not
        // the root, so nothing re-selects it on our behalf.
        EntityId light;
        for (EntityId entity : host.GetScene().GetAllEntities())
            if (host.GetRegistry().Components.TryGet<PointLightComponent>(entity)
                != nullptr)
                light = entity;
        ASSERT_TRUE(light.IsValid());
        const PersistentEntityId lightId = IdOf(host, light);

        Selection.ApplySelection(SelectableRef::EntitySelection(
            host.GetScene().GetRegistry().Id, light));
        ASSERT_EQ(Selection.GetPrimarySelection().Entity, light);

        host.RebuildSceneProjection();

        // Guard against a vacuous test: the rebuild must really have recreated
        // the entity under a different handle, or there was nothing to survive.
        const EntityId rebuilt = FindById(host, lightId);
        ASSERT_TRUE(rebuilt.IsValid());
        ASSERT_NE(rebuilt, light) << "the rebuild did not recreate the entity";

        const SelectableRef primary = Selection.GetPrimarySelection();
        EXPECT_TRUE(primary.IsValid());
        EXPECT_EQ(primary.Entity, rebuilt)
            << "the selection must follow the entity to its new handle";
        EXPECT_EQ(primary.Stable, lightId);
        ASSERT_EQ(Selection.GetSelection().size(), 1u);
        EXPECT_EQ(Selection.GetSelection()[0].Entity, rebuilt);
    }

    // The other half of the contract: an entity that is genuinely gone leaves
    // the selection rather than lingering as an unresolvable ref.
    TEST_F(SceneInstanceCommandTest, SelectionDropsWhatTheRebuildRemoved)
    {
        EditorDocument host(Logging);
        host.SetContentRoots({ Root });
        Selection.BindDocument(&host.GetScene().GetRegistry().Components);
        host.SetHandleObserver([this] { Selection.RetargetToDocument(); });

        const std::unique_ptr<ICommand> place = Place("asset://props/door.sscene", Transform3f::Identity(), host);
        ASSERT_NE(place, nullptr);

        EntityId light;
        for (EntityId entity : host.GetScene().GetAllEntities())
            if (host.GetRegistry().Components.TryGet<PointLightComponent>(entity)
                != nullptr)
                light = entity;
        ASSERT_TRUE(light.IsValid());
        Selection.ApplySelection(SelectableRef::EntitySelection(
            host.GetScene().GetRegistry().Id, light));
        ASSERT_FALSE(Selection.GetSelection().empty());

        const SceneInstanceId owner = host.SceneInstanceOwnerOf(light);
        ASSERT_TRUE(owner.IsValid());
        ASSERT_TRUE(host.RemoveSceneInstance(owner));

        EXPECT_TRUE(Selection.GetSelection().empty())
            << "a removed entity must not stay selected";
        EXPECT_FALSE(Selection.GetPrimarySelection().IsValid());
    }

    TEST_F(SceneInstanceCommandTest, BreakSeversTheLinkAndUndoRestoresIt)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        auto* lamp = host.GetScene().GetRegistry()
                         .Components.TryGet<PointLightComponent>(light);
        ASSERT_NE(lamp, nullptr);
        lamp->Intensity = 40.0f; // an override the break must not lose

        BreakSceneInstanceCommand command(SceneInstanceId{ 0xf0 }, host);
        command.Execute();

        // Severed: same entities, no link, and the save writes them as locals.
        ASSERT_EQ(host.GetScene().GetEntityCount(), 4u);
        const EntityId root = FindById(host, PersistentEntityId{ 0xf0 });
        EXPECT_FALSE(host.IsSceneInstanceRoot(root));
        EXPECT_FALSE(host.IsSceneInstanceMember(
            FindById(host, PersistentEntityId{ 0x201 })));
        const std::string severed = host.ToSceneText();
        EXPECT_EQ(severed.find("instances"), std::string::npos);
        EXPECT_NE(severed.find("PointLight"), std::string::npos);

        command.Undo();
        ASSERT_EQ(host.GetScene().GetEntityCount(), 4u);
        EXPECT_TRUE(host.IsSceneInstanceRoot(
            FindById(host, PersistentEntityId{ 0xf0 })));
        // The edit made before the break came back as the override it was.
        const auto* restored = host.GetScene().GetRegistry()
                                   .Components.TryGet<PointLightComponent>(
                                       FindById(host, PersistentEntityId{ 0x202 }));
        ASSERT_NE(restored, nullptr);
        EXPECT_EQ(restored->Intensity, 40.0f);
    }

    TEST_F(SceneInstanceCommandTest, ReparentRefusesMembersAndAllowsTheRoot)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId local = FindById(host, PersistentEntityId{ 0xaa });
        const EntityId root = FindById(host, PersistentEntityId{ 0xf0 });
        const EntityId body = FindById(host, PersistentEntityId{ 0x201 });

        const std::array member{ body };
        EXPECT_EQ(MakeReparentEntitiesCommand(member, local,
                      ReparentTransformRule::KeepWorld, host.GetScene(), host),
                  nullptr);

        // The root is the placement and moves freely; unparenting it round
        // trips through the record's parent field.
        const std::array roots{ root };
        auto command = MakeReparentEntitiesCommand(roots, EntityId{},
            ReparentTransformRule::KeepWorld, host.GetScene(), host);
        ASSERT_NE(command, nullptr);
        command->Execute();

        EditorDocument reloaded = LoadHost(host.ToSceneText());
        EXPECT_EQ(reloaded.GetScene().GetParent(
                      FindById(reloaded, PersistentEntityId{ 0xf0 })),
                  EntityId{});
    }
} // namespace

namespace
{
    TEST_F(SceneInstanceCommandTest, APlacedInstanceCooksIntoTheRuntimeScene)
    {
        // Author the host on disk: one placement, saved through the document.
        EditorDocument host(Logging);
        host.SetContentRoots({ Root });
        Transform3f placement = Transform3f::Identity();
        placement.Position = Vec3d{ 5.0f, 0.0f, 0.0f };
        const std::unique_ptr<ICommand> place = Place("asset://props/door.sscene", placement, host);
        ASSERT_NE(place, nullptr);
        fs::create_directories(Root / "levels");
        fs::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat", std::ios::trunc) << "{}";
        ASSERT_TRUE(host.SaveAs((Root / "levels/host.sscene").generic_string()));

        // The cook loads the same projecting document, so the expanded
        // entities -- authored identity included -- are simply part of the
        // scene it bakes.
        const DocumentCookResult cooked =
            CookDocument(Root / "levels/host.sscene", Root);
        ASSERT_TRUE(cooked.Success) << cooked.Error;

        const SmapContents scene = ReadCookedScene(cooked.CookedScenePath);

        // The light the door contributes, under its minted id, at rest in the
        // cooked output the runtime will stream.
        std::vector<PersistentEntityId> cookedLightIds;
        for (const SmapEntityRecord& record : scene.Entities)
            if (FindCookedComponent(record, "PointLight") != nullptr)
                cookedLightIds.push_back(record.Persistent);
        EXPECT_FALSE(cookedLightIds.empty());

        // D1: every expanded member carries its placement's identity into the
        // cooked scene -- one scene_instance id across the group, the source
        // named (as the stamped ref or the bare path, per the id map).
        std::vector<std::string> groupIds;
        for (const SmapEntityRecord& record : scene.Entities)
            if (const JsonValue* payload =
                    FindCookedComponent(record, "scene_instance"))
            {
                ASSERT_TRUE(payload->IsObject());
                const JsonValue* instanceId = payload->Find("id");
                ASSERT_NE(instanceId, nullptr);
                ASSERT_TRUE(instanceId->IsString());
                groupIds.push_back(instanceId->AsString());
                ASSERT_NE(payload->Find("source"), nullptr);
            }
        // Root + light. The brush body bakes into cell geometry rather than
        // passing through, so it carries no membership.
        ASSERT_GE(groupIds.size(), 2u);
        for (const std::string& id : groupIds)
            EXPECT_EQ(id, groupIds.front());

        const EditorDocument reloaded = [&]
        {
            EditorDocument doc(Logging);
            doc.SetContentRoots({ Root });
            EXPECT_TRUE(doc.Load((Root / "levels/host.sscene").generic_string()));
            return doc;
        }();
        for (EntityId entity : reloaded.GetScene().GetAllEntities())
            if (reloaded.IsSceneInstanceMember(entity)
                && reloaded.GetRegistry().Components
                       .TryGet<PointLightComponent>(entity) != nullptr)
            {
                const PersistentEntityId id = IdOf(reloaded, entity);
                EXPECT_NE(std::find(cookedLightIds.begin(), cookedLightIds.end(),
                                    id),
                          cookedLightIds.end())
                    << "cooked identity must be the minted id";
            }
    }
} // namespace

#include "document/commands/DeleteEntityCommand.h"

namespace
{
    TEST_F(SceneInstanceCommandTest, PlaceDeletePlaceAgainDoesNotCrash)
    {
        // A second source, so the second drag is a different scene.
        {
            EditorDocument lamp(Logging);
            const EntityId bulb = lamp.GetScene().CreateEntity(Vec3d{ 0, 1, 0 });
            PointLightComponent light{};
            light.Intensity = 2.0f;
            lamp.GetScene().GetRegistry().Components.AddComponent(bulb, light);
            ASSERT_TRUE(lamp.SaveAs((Root / "props/lamp.sscene").generic_string()));
        }

        EditorDocument host(Logging);
        host.SetContentRoots({ Root });

        const std::unique_ptr<ICommand> place = Place("asset://props/door.sscene", Transform3f::Identity(), host);
        ASSERT_NE(place, nullptr);

        // Delete the placement the way the hierarchy panel does: the selected
        // root expands to its subtree.
        const SelectableRef primary = Selection.GetPrimarySelection();
        ASSERT_TRUE(primary.IsValid());
        const EntityId root = primary.Entity;
        auto erase = MakeDeleteEntitiesCommand(
            std::span<const EntityId>(&root, 1), host.GetScene(), host, Selection);
        erase->Execute();
        EXPECT_EQ(host.GetScene().GetEntityCount(), 0u);

        // The second drag.
        const std::unique_ptr<ICommand> placeAgain = Place("asset://props/lamp.sscene", Transform3f::Identity(), host);
        ASSERT_NE(placeAgain, nullptr);
        EXPECT_EQ(host.GetScene().GetEntityCount(), 2u); // lamp root + bulb

        // And a same-source double placement, the other half of the report.
        const std::unique_ptr<ICommand> placeDoor = Place("asset://props/door.sscene", Transform3f::Identity(), host);
        ASSERT_NE(placeDoor, nullptr);
        EXPECT_EQ(host.GetScene().GetEntityCount(), 5u);
        const std::unique_ptr<ICommand> placeDoorTwice = Place("asset://props/door.sscene", Transform3f::Identity(), host);
        ASSERT_NE(placeDoorTwice, nullptr);
        EXPECT_EQ(host.GetScene().GetEntityCount(), 8u);
    }
} // namespace

#include "document/commands/RenameEntityCommand.h"
#include "document/commands/SetSceneOriginCommand.h"

namespace
{
    TEST_F(SceneInstanceCommandTest, RenamingThePlacementRootPersistsInTheRecord)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId root = FindById(host, PersistentEntityId{ 0xf0 });
        auto rename = MakeRenameEntityCommand(root, "Front Door",
                                              host.GetScene(), host);
        ASSERT_NE(rename, nullptr);
        rename->Execute();

        const std::string saved = host.ToSceneText();
        EXPECT_NE(saved.find("name: \"Front Door\""), std::string::npos) << saved;

        EditorDocument reloaded = LoadHost(saved);
        const EntityId again = FindById(reloaded, PersistentEntityId{ 0xf0 });
        const auto* name = reloaded.GetRegistry()
                               .Components.TryGet<EntityNameComponent>(again);
        ASSERT_NE(name, nullptr);
        EXPECT_EQ(std::string(name->Value.View()), "Front Door");
    }

    TEST_F(SceneInstanceCommandTest, SetSceneOriginShiftsRootsAndUndoRestores)
    {
        EditorDocument host = LoadHost(HostText());
        const EntityId local = FindById(host, PersistentEntityId{ 0xaa });
        const EntityId body = FindById(host, PersistentEntityId{ 0x201 });
        host.GetScene().RefreshDerivedTransforms();
        const Vec3d bodyBefore =
            ComposeWorldTransform(host.GetRegistry().Components, body).Position;

        // The body should sit at the origin afterwards; everything shifts by
        // its world position, children following their roots.
        auto command = MakeSetSceneOriginCommand(host.GetScene(), host, bodyBefore);
        ASSERT_NE(command, nullptr);
        command->Execute();
        host.GetScene().RefreshDerivedTransforms();

        const Vec3d bodyAfter =
            ComposeWorldTransform(host.GetRegistry().Components, body).Position;
        EXPECT_NEAR(bodyAfter.X, 0.0f, 1.0e-4f);
        EXPECT_NEAR(bodyAfter.Y, 0.0f, 1.0e-4f);
        EXPECT_NEAR(bodyAfter.Z, 0.0f, 1.0e-4f);
        // The local root moved by the same shift.
        EXPECT_NEAR(ComposeWorldTransform(host.GetRegistry().Components, local).Position.X,
                    -bodyBefore.X, 1.0e-4f);

        command->Undo();
        host.GetScene().RefreshDerivedTransforms();
        EXPECT_NEAR(ComposeWorldTransform(host.GetRegistry().Components, body).Position.X,
                    bodyBefore.X, 1.0e-4f);
    }
} // namespace

#include "cook/BrushCookInput.h"

namespace
{
    TEST_F(SceneInstanceCommandTest, AProjectedBrushBakesLikeAnAuthoredOne)
    {
        // The same door, authored directly and arrived through a placement.
        EditorDocument direct(Logging);
        direct.SetDefaultMaterial(AssetRef{ AssetType::Material,
                                            "asset://materials/dev/gray.smat" });
        (void)direct.GetScene().CreateBrush(Vec3d{ 5.0f, 1.0f, 0.0f });
        direct.GetScene().RefreshDerivedTransforms();
        const std::vector<CookBrushGeometry> authored =
            CollectCookBrushes(direct).Render;

        EditorDocument host = LoadHost(HostText());
        host.SetDefaultMaterial(AssetRef{ AssetType::Material,
                                          "asset://materials/dev/gray.smat" });
        host.GetScene().RefreshDerivedTransforms();
        const std::vector<CookBrushGeometry> projected =
            CollectCookBrushes(host).Render;

        ASSERT_EQ(authored.size(), 1u);
        ASSERT_EQ(projected.size(), 1u);
        ASSERT_EQ(projected[0].Faces.size(), authored[0].Faces.size());

        for (std::size_t f = 0; f < projected[0].Faces.size(); ++f)
        {
            const CookFace& copy = projected[0].Faces[f];
            const CookFace& original = authored[0].Faces[f];
            EXPECT_EQ(copy.Material.Path, original.Material.Path)
                << "face " << f << " material diverged";
            EXPECT_FALSE(copy.Material.Path.empty());
            ASSERT_EQ(copy.Triangles.size(), original.Triangles.size());
            for (std::size_t v = 0; v < copy.Triangles.size(); ++v)
            {
                const Vec3d n = copy.Triangles[v].Normal;
                EXPECT_NEAR(n.Magnitude(), 1.0f, 1.0e-3f)
                    << "face " << f << " vertex " << v << " normal degenerate: ("
                    << n.X << ", " << n.Y << ", " << n.Z << ")";
                const Vec3d expected = original.Triangles[v].Normal;
                EXPECT_NEAR(n.Dot(expected), 1.0f, 1.0e-3f)
                    << "face " << f << " vertex " << v << " normal diverged";
            }
        }
    }

    TEST_F(SceneProjectionTest, AnAddARemovalAndAnEditOnAMemberAreOnePatch)
    {
        EditorDocument host = LoadHost(HostText());
        World& world = host.GetScene().GetRegistry().Components;
        const EntityId light = FindById(host, PersistentEntityId{ 0x202 });
        world.RemoveComponent<PointLightComponent>(light);
        world.AddComponent(light, SpotLightComponent{});
        world.TryGet<LocalTransform>(light)->Value.Position.X = 4.0f;
        const std::string saved = host.ToSceneText();
        EXPECT_EQ(saved.find("remove:"), std::string::npos) << saved;
        EXPECT_EQ(saved.find("add:"), std::string::npos) << saved;
        EXPECT_NE(saved.find("PointLight: null"), std::string::npos) << saved;
        EXPECT_NE(saved.find("SpotLight: {"), std::string::npos) << saved;

        EditorDocument reloaded = LoadHost(saved);
        const EntityId again = FindById(reloaded, PersistentEntityId{ 0x202 });
        World& loaded = reloaded.GetScene().GetRegistry().Components;
        EXPECT_EQ(loaded.TryGet<PointLightComponent>(again), nullptr);
        EXPECT_NE(loaded.TryGet<SpotLightComponent>(again), nullptr);
        EXPECT_EQ(reloaded.ToSceneText(), saved);
    }
} // namespace
