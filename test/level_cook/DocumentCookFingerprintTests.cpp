// Stage 2: per-step identities compose in dependency order, so changing one
// input moves exactly the fingerprints that mechanically depend on it.

#include "document/DocumentBakeOcclusion.h"
#include "document/DocumentCookFingerprints.h"
#include "document/DocumentCookSnapshot.h"
#include "document/DocumentSerialization.h"

#include <navigation/NavLinkComponent.h>
#include <render/ZoneLightmapComponent.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

namespace
{
    DocumentCookSnapshot MakeLitSnapshot()
    {
        DocumentCookSnapshot snapshot;
        snapshot.PassthroughScene = JsonValue(JsonValue::Object{});

        BakeDirectLight light{};
        light.Kind = BakeLightKind::Point;
        light.Position = Vec3d{ 1.0, 2.0, 3.0 };
        light.Intensity = 10.0f;
        light.Range = 8.0f;
        snapshot.BakeLights.push_back(light);
        return snapshot;
    }

    DocumentCookFingerprints Compute(const DocumentCookSnapshot& snapshot)
    {
        return ComputeDocumentCookFingerprints(snapshot, EditorSceneSerializers(), 16.0, {});
    }
} // namespace

TEST(DocumentCookFingerprints, LuxelSizeMovesSurfacesNotOcclusion)
{
    const DocumentCookFingerprints base = Compute(MakeLitSnapshot());

    DocumentCookSnapshot changed = MakeLitSnapshot();
    changed.Lighting.LuxelSize += 0.1f;
    const DocumentCookFingerprints after = Compute(changed);

    EXPECT_NE(base.LightmapSurfaces, after.LightmapSurfaces);
    EXPECT_EQ(base.Occlusion, after.Occlusion);
    EXPECT_EQ(base.Brush, after.Brush);
    EXPECT_NE(base.Document, after.Document);
}

TEST(DocumentCookFingerprints, WhatAMaterialIsMadeOfMovesTheDocumentAlone)
{
    DocumentCookSnapshot changed = MakeLitSnapshot();
    changed.Surfaces["asset://materials/floor.smat"] = "surface.metal";
    const DocumentCookFingerprints base = Compute(MakeLitSnapshot());
    const DocumentCookFingerprints after = Compute(changed);

    EXPECT_NE(base.Document, after.Document);
    EXPECT_EQ(base.Brush, after.Brush);
    EXPECT_EQ(base.LightmapSurfaces, after.LightmapSurfaces);
}

TEST(DocumentCookFingerprints, AFormatsVersionMovesTheDocumentAndOnlyTheStepsThatWriteIt)
{
    const DocumentCookSnapshot snapshot = MakeLitSnapshot();
    const DocumentCookFingerprints base = Compute(snapshot);
    struct Case
    {
        const char* Format;
        std::uint32_t CookedFormatVersions::*Version;
        bool Lightmaps;
        bool Probes;
    };
    for (const Case& format : { Case{ "scene", &CookedFormatVersions::Scene, false, false },
                                Case{ "mesh", &CookedFormatVersions::Mesh, false, false },
                                Case{ "texture", &CookedFormatVersions::Texture, true, false },
                                Case{ "collision", &CookedFormatVersions::Collision, false, false },
                                Case{ "physics library", &CookedFormatVersions::CollisionBackend, false, false },
                                Case{ "probes", &CookedFormatVersions::Probes, false, true },
                                Case{ "navigation", &CookedFormatVersions::Navigation, false, false },
                                Case{ "acoustics", &CookedFormatVersions::Acoustics, false, false } })
    {
        SCOPED_TRACE(format.Format);
        CookedFormatVersions formats;
        ++(formats.*format.Version);
        const DocumentCookFingerprints after =
            ComputeDocumentCookFingerprints(snapshot, EditorSceneSerializers(), 16.0, {}, {}, formats);
        EXPECT_NE(after.Document, base.Document);
        EXPECT_EQ(after.Direct != base.Direct, format.Lightmaps);
        EXPECT_EQ(after.Ao != base.Ao, format.Lightmaps);
        EXPECT_EQ(after.Probe != base.Probe, format.Probes);
        EXPECT_EQ(after.Occlusion, base.Occlusion);
    }
}

TEST(DocumentCookFingerprints, OnlyWhatTheAcousticBakeReadsMovesAcoustics)
{
    DocumentCookSnapshot base = MakeLitSnapshot();
    StaticCollisionGeometry& solid = base.Acoustics.emplace().Solid;
    solid.Positions = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 4.0f }, { 4.0f, 0.0f, 0.0f } };
    solid.Indices = { 0, 1, 2 };
    solid.TriangleSurfaces = { 0 };
    base.Acoustics->NeighbourSolids.push_back({ { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 0.0f } });
    const DocumentCookFingerprints before = Compute(base);
    EXPECT_NE(before.Acoustics, 0u);
    EXPECT_EQ(DocumentCookStepFingerprint(before, CookStepIds::Acoustics), before.Acoustics);

    const std::vector<std::pair<const char*, void (*)(DocumentCookSnapshot&)>> read = {
        { "a corner", [](DocumentCookSnapshot& s) { s.Acoustics->Solid.Positions[1].Z = 5.0f; } },
        { "what a triangle is made of",
          [](DocumentCookSnapshot& s) {
              s.Acoustics->Solid.Surfaces.push_back("surface.wood");
              s.Acoustics->Solid.TriangleSurfaces[0] = 1;
          } },
        { "a neighbour's corner", [](DocumentCookSnapshot& s) { s.Acoustics->NeighbourSolids[0].V0.Y = 1.5f; } },
        { "the space baked", [](DocumentCookSnapshot& s) { s.Acoustics->Zone.Max.Y += 1.0f; } },
        { "the smallest cell", [](DocumentCookSnapshot& s) { s.Acoustics->Params.SmallestCell *= 2.0f; } },
        { "the cell limit", [](DocumentCookSnapshot& s) { s.Acoustics->Params.MaxCells *= 2; } },
        { "the node limit", [](DocumentCookSnapshot& s) { s.Acoustics->Params.MaxNodes *= 2; } },
    };
    for (const auto& [name, change] : read)
    {
        SCOPED_TRACE(name);
        DocumentCookSnapshot changed = base;
        change(changed);
        EXPECT_NE(Compute(changed).Acoustics, before.Acoustics);
        EXPECT_NE(Compute(changed).Document, before.Document);
        EXPECT_EQ(Compute(changed).Direct, before.Direct);
    }

    DocumentCookSnapshot relit = base;
    relit.BakeLights[0].Intensity += 1.0f;
    relit.Surfaces["asset://materials/floor.smat"] = "surface.metal";
    EXPECT_EQ(Compute(relit).Acoustics, before.Acoustics);

    DocumentCookSnapshot unasked = base;
    unasked.Acoustics.reset();
    EXPECT_EQ(Compute(unasked).Acoustics, 0u);
}

TEST(DocumentCookFingerprints, AoParamsMoveAoNotDirect)
{
    const DocumentCookFingerprints base = Compute(MakeLitSnapshot());

    DocumentCookSnapshot changed = MakeLitSnapshot();
    changed.Lighting.Ao.MaxDistance += 0.5f;
    const DocumentCookFingerprints after = Compute(changed);

    EXPECT_NE(base.Ao, after.Ao);
    EXPECT_EQ(base.Direct, after.Direct);
    EXPECT_EQ(base.LightmapSurfaces, after.LightmapSurfaces);
}

TEST(DocumentCookFingerprints, DirectLightMovesDirectNotSurfaces)
{
    const DocumentCookFingerprints base = Compute(MakeLitSnapshot());

    DocumentCookSnapshot changed = MakeLitSnapshot();
    changed.BakeLights[0].Intensity += 5.0f;
    const DocumentCookFingerprints after = Compute(changed);

    EXPECT_NE(base.Direct, after.Direct);
    EXPECT_EQ(base.LightmapSurfaces, after.LightmapSurfaces);
    EXPECT_EQ(base.Occlusion, after.Occlusion);
    // AO's identity is surfaces + occlusion + AO params, never the direct-light
    // texture, so moving a light reuses AO unchanged.
    EXPECT_EQ(base.Ao, after.Ao);
}

namespace
{
    LinkedBakeHalo MakeLinkedHalo(std::uint64_t link, float x)
    {
        LinkedBakeHalo halo;
        halo.Link = LinkId{ link };
        halo.Direction = 1u;
        halo.Destination.Origin = Vec3d{ x, 2.0, 0.0 };
        halo.Source.Origin = Vec3d{ x + 50.0f, 2.0, 0.0 };
        halo.LightmapTriangleHash = 0x1234u + link;
        halo.ProbeTriangleHash = 0x5678u + link;
        BakeDirectLight light{};
        light.Position = Vec3d{ x + 50.0f, 2.0, -2.0 };
        light.Range = 8.0f;
        halo.DirectLights.push_back(light);
        halo.BounceLights.push_back(light);
        return halo;
    }

    DocumentCookFingerprints ComputeLinked(const DocumentCookSnapshot& snapshot)
    {
        const std::vector<const LinkedBakeHalo*> linked = SelectLinkedBakeHalos(snapshot);
        return ComputeDocumentCookFingerprints(snapshot, EditorSceneSerializers(), 16.0, {}, linked);
    }
} // namespace

TEST(DocumentCookFingerprints, ALinkedHaloFrameMovesDirectProbeAndDocumentNotAo)
{
    DocumentCookSnapshot base = MakeLitSnapshot();
    base.LinkedHalos.push_back(MakeLinkedHalo(5, 0.0f));
    DocumentCookSnapshot moved = base;
    moved.LinkedHalos[0].Destination.Origin.X += 0.5f;

    const DocumentCookFingerprints before = ComputeLinked(base);
    const DocumentCookFingerprints after = ComputeLinked(moved);
    EXPECT_NE(before.Direct, after.Direct);
    EXPECT_NE(before.Probe, after.Probe);
    EXPECT_NE(before.Document, after.Document);
    EXPECT_EQ(before.Brush, after.Brush);
    EXPECT_EQ(before.LightmapSurfaces, after.LightmapSurfaces);
    // Neither occlusion nor AO follows a link.
    EXPECT_EQ(before.Occlusion, after.Occlusion);
    EXPECT_EQ(before.Ao, after.Ao);
    EXPECT_EQ(before.Occlusion, Compute(MakeLitSnapshot()).Occlusion);
    EXPECT_EQ(before.Ao, Compute(MakeLitSnapshot()).Ao);
}

TEST(DocumentCookFingerprints, ALinkedLightMovesDirectNotOcclusion)
{
    DocumentCookSnapshot base = MakeLitSnapshot();
    base.LinkedHalos.push_back(MakeLinkedHalo(5, 0.0f));
    DocumentCookSnapshot brighter = base;
    brighter.LinkedHalos[0].DirectLights[0].Intensity += 5.0f;

    const DocumentCookFingerprints before = ComputeLinked(base);
    const DocumentCookFingerprints after = ComputeLinked(brighter);
    EXPECT_NE(before.Direct, after.Direct);
    EXPECT_NE(before.Document, after.Document);
    EXPECT_EQ(before.Occlusion, after.Occlusion);
    EXPECT_EQ(before.Ao, after.Ao);
}

TEST(DocumentCookFingerprints, LinkedHaloOrderDoesNotMatter)
{
    DocumentCookSnapshot forward = MakeLitSnapshot();
    forward.LinkedHalos = { MakeLinkedHalo(5, 0.0f), MakeLinkedHalo(9, 10.0f) };
    DocumentCookSnapshot backward = MakeLitSnapshot();
    backward.LinkedHalos = { MakeLinkedHalo(9, 10.0f), MakeLinkedHalo(5, 0.0f) };

    const DocumentCookFingerprints a = ComputeLinked(forward);
    const DocumentCookFingerprints b = ComputeLinked(backward);
    EXPECT_EQ(a.Occlusion, b.Occlusion);
    EXPECT_EQ(a.Direct, b.Direct);
    EXPECT_EQ(a.Probe, b.Probe);
    EXPECT_EQ(a.Document, b.Document);
}

TEST(DocumentCookFingerprints, ALinkedHaloCarryingNoDirectLightIsIgnoredWithoutProbes)
{
    DocumentCookSnapshot dark = MakeLitSnapshot();
    dark.LinkedHalos.push_back(MakeLinkedHalo(5, 0.0f));
    dark.LinkedHalos[0].DirectLights.clear();
    EXPECT_TRUE(SelectLinkedBakeHalos(dark).empty());

    const DocumentCookFingerprints withDark = ComputeLinked(dark);
    const DocumentCookFingerprints without = Compute(MakeLitSnapshot());
    EXPECT_EQ(withDark.Document, without.Document);
    EXPECT_EQ(withDark.Direct, without.Direct);

    dark.ProbeVolumes.push_back(ProbeVolumeInput{});
    EXPECT_EQ(SelectLinkedBakeHalos(dark).size(), 1u) << "a probe ray sees through any link";
}

TEST(DocumentCookFingerprints, EachLinkedUseRestalesOnlyItsOwnProduct)
{
    DocumentCookSnapshot base = MakeLitSnapshot();
    base.ProbeVolumes.push_back(ProbeVolumeInput{});
    base.LinkedHalos.push_back(MakeLinkedHalo(5, 0.0f));
    const DocumentCookFingerprints before = ComputeLinked(base);

    DocumentCookSnapshot probeEdit = base;
    probeEdit.LinkedHalos[0].ProbeTriangleHash += 1;
    probeEdit.LinkedHalos[0].BounceLights[0].Intensity += 1.0f;
    const DocumentCookFingerprints afterProbe = ComputeLinked(probeEdit);
    EXPECT_NE(afterProbe.Probe, before.Probe);
    EXPECT_EQ(afterProbe.Direct, before.Direct);

    DocumentCookSnapshot lightmapEdit = base;
    lightmapEdit.LinkedHalos[0].LightmapTriangleHash += 1;
    const DocumentCookFingerprints afterLightmap = ComputeLinked(lightmapEdit);
    EXPECT_NE(afterLightmap.Direct, before.Direct);
    EXPECT_EQ(afterLightmap.Probe, before.Probe);
}

TEST(DocumentCookFingerprints, HowALightmapIsStoredMovesTheDocument)
{
    const DocumentCookSnapshot snapshot = MakeLitSnapshot();
    ComponentSerializerRegistry serializers;
    const std::uint64_t without = ComputeDocumentCookFingerprints(snapshot, serializers, 16.0, {}).Document;
    ASSERT_EQ(serializers.Register(std::make_unique<ComponentSerializer<ZoneLightmapComponent>>()),
              ComponentSerializerRegistry::RegisterResult::Added);
    EXPECT_NE(ComputeDocumentCookFingerprints(snapshot, serializers, 16.0, {}).Document, without);
}

// A change that should not touch such a zone must keep these, or every one of
// its lightmaps is baked again. Document also moves with the document cook's version.
TEST(DocumentCookFingerprints, AZoneNoLinkLightsKeepsItsFingerprints)
{
    DocumentCookSnapshot snapshot = MakeLitSnapshot();
    ProbeVolumeInput volume;
    volume.Grid.DimsX = 2;
    volume.Grid.DimsY = 2;
    volume.Grid.DimsZ = 2;
    snapshot.ProbeVolumes.push_back(volume);
    snapshot.BounceLights = snapshot.BakeLights;
    // Fixed, so that raising a format's version does not move what this pins.
    const CookedFormatVersions formats{ .Scene = 1, .Mesh = 1, .Texture = 1, .Collision = 1, .CollisionBackend = 1,
                                        .Probes = 1, .Navigation = 1, .Acoustics = 1 };
    // Its own registry, so that what other tests register does not move these either.
    const ComponentSerializerRegistry serializers;
    const DocumentCookFingerprints fingerprints =
        ComputeDocumentCookFingerprints(snapshot, serializers, 16.0, {}, {}, formats);
    EXPECT_EQ(fingerprints.Occlusion, 0xdef68ad3df5a16cfull);
    EXPECT_EQ(fingerprints.Direct, 0x659b5a536cf363f1ull);
    EXPECT_EQ(fingerprints.Ao, 0x6eda3616e040e142ull);
    EXPECT_EQ(fingerprints.Probe, 0xf564f6d346512710ull);
    EXPECT_EQ(fingerprints.Document, 0x9724e86b391c11caull);
}

TEST(DocumentCookFingerprints, AWorldLinksNavigationRestalesTheDocumentOnlyWhenItCooksNavigation)
{
    DocumentCookSnapshot unlinked = MakeLitSnapshot();
    unlinked.Navigation = NavigationSettings{};
    NavLinkRecord through;
    through.Id = NavLinkId{ 0x51 };
    through.Traversal = "navigation.traversal.world_link";
    through.Directions = NavLinkDirectionForward;
    through.Entry = Vec3d(1.0f, 0.0f, 0.0f);
    through.Exit = Vec3d(9.0f, 0.0f, 0.0f);
    DocumentCookSnapshot linked = unlinked;
    linked.WorldLinkNavLinks.push_back(through);
    EXPECT_NE(Compute(unlinked).Document, Compute(linked).Document);
    EXPECT_EQ(Compute(unlinked).Direct, Compute(linked).Direct) << "navigation restales no light";

    DocumentCookSnapshot moved = linked;
    moved.WorldLinkNavLinks[0].Exit.X += 1.0f;
    EXPECT_NE(Compute(linked).Document, Compute(moved).Document);

    DocumentCookSnapshot noNavigation = linked;
    noNavigation.Navigation.reset();
    DocumentCookSnapshot neither = unlinked;
    neither.Navigation.reset();
    EXPECT_EQ(Compute(noNavigation).Document, Compute(neither).Document)
        << "a project that cooks no navigation is not restaled by a link";
}
