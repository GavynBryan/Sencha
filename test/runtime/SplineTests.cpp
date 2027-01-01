#include <core/composition/JsonComposition.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <spline/Spline.h>
#include <spline/SplineSerializer.h>
#include <world/build/EntityBuildPackage.h>
#include <world/registry/Registry.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/EntityPatch.h>
#include <world/serialization/SceneSerializationContext.h>

#include <gtest/gtest.h>

#include <array>
#include <string_view>
#include <vector>

// A spline on an entity: what is written of it, and that its curve is always the one its knots make.

namespace
{
constexpr std::string_view kBend = R"({"closed":true,"knots":[
    {"position":[0,0,0],"leave":[0,0,-4]},
    {"position":[10,2,-10],"arrive":[-4,0,0],"leave":[4,0,0],"roll":30},
    {"position":[20,0,0]}]})";

struct SplineScene
{
    LoggingProvider Logging;
    Registry Scene;
    World& Entities = Scene.Components;
    SceneSerializationContext Context{ Logging };
    ComponentSerializerRegistry Serializers;
    const IComponentSerializer* Serializer = nullptr;
    EntityId Track;

    SplineScene()
    {
        Entities.RegisterComponent<Spline>();
        EXPECT_EQ(Serializers.Register(MakeSplineSerializer()), ComponentSerializerRegistry::RegisterResult::Added);
        Serializer = Serializers.FindByType(ResolveComponentTypeId<Spline>());
        Track = Entities.CreateEntity();
    }

    bool Load(const JsonValue& json)
    {
        JsonReadArchive archive(json);
        return Serializers.FindByType(ResolveComponentTypeId<Spline>())->LoadIntoWorld(archive, Track, Entities, Context);
    }

    JsonValue Save()
    {
        JsonWriteArchive archive;
        EXPECT_TRUE(Serializer->Save(archive, Track, Entities, Context));
        return archive.TakeValue();
    }

    [[nodiscard]] double Length() const
    {
        const CubicSpline* curve = SplineCurveOf(Entities, Track);
        return curve != nullptr ? curve->Length() : -1.0;
    }

    [[nodiscard]] std::size_t ListsKept() const { return Entities.TryGetResource<SplineStore>()->Lists().Stats().Live; }
};

std::array<SplineKnot, 2> LineOf(float metres)
{
    return { SplineKnot{}, SplineKnot{ .Position = Vec3d(0.0f, 0.0f, -metres) } };
}
} // namespace

TEST(Spline, IsTheSameAfterASaveAndALoad)
{
    SplineScene first;
    ASSERT_TRUE(first.Load(*JsonParse(kBend)));
    const std::span<const SplineKnot> knots = SplineKnotsOf(first.Entities, first.Track);
    ASSERT_EQ(knots.size(), 3u);
    EXPECT_EQ(knots[1].Arrive, Vec3d(-4, 0, 0));
    EXPECT_EQ(knots[1].RollDegrees, 30.0f);
    EXPECT_EQ(knots[2].Leave, Vec3d::Zero());
    EXPECT_TRUE(SplineCurveOf(first.Entities, first.Track)->IsClosed());

    SplineScene second;
    ASSERT_TRUE(second.Load(first.Save()));
    EXPECT_EQ(JsonStringify(second.Save()), JsonStringify(first.Save()));
    EXPECT_EQ(second.Length(), first.Length());
}

TEST(Spline, IsTheSameOutOfACookedLevel)
{
    SplineScene scene;
    ASSERT_TRUE(scene.Load(*JsonParse(kBend)));
    SmapContents written;
    written.Entities.emplace_back().Components.emplace_back(ResolveComponentTypeId<Spline>(), scene.Save());
    std::vector<std::byte> bytes;
    SmapError error;
    ASSERT_TRUE(WriteSmap(written, scene.Serializers, bytes, &error)) << error.Message;
    SmapContents read;
    ASSERT_TRUE(ReadSmap(bytes, scene.Serializers, read, &error)) << error.Message;

    SplineScene level;
    ASSERT_TRUE(level.Load(read.Entities.at(0).Components.at(0).second));
    EXPECT_EQ(level.Length(), scene.Length());
}

TEST(Spline, WithNothingWrittenHasNoLength)
{
    SplineScene scene;
    ASSERT_TRUE(scene.Load(*JsonParse("{}")));
    EXPECT_EQ(scene.Length(), 0.0);
    EXPECT_TRUE(SplineKnotsOf(scene.Entities, scene.Track).empty());
}

TEST(Spline, AKnotWithNoPlaceOrTheWrongKindOfValueIsRefused)
{
    for (const std::string_view form : { R"({"knots":[{"roll":30}]})", R"({"knots":[{"position":[1,2]}]})",
                                         R"({"knots":[{"position":[1,2,3],"leave":"up"}]})", R"({"knots":{}})",
                                         R"({"knots":[{"position":[1e39,0,0]}]})",
                                         R"({"knots":[{"position":[0,0,0]},{"position":[1e20,0,0]}]})",
                                         R"({"knots":[{"position":[0,0,0],"roll":1e39}]})" })
    {
        SplineScene scene;
        EXPECT_FALSE(scene.Load(*JsonParse(form))) << form;
        EXPECT_EQ(SplineCurveOf(scene.Entities, scene.Track), nullptr) << form;
    }
}

TEST(Spline, OpenedInPlayItsSaveSaysSoOverAClosedPrefab)
{
    SplineScene scene;
    ASSERT_TRUE(scene.Load(*JsonParse(kBend)));
    const std::vector<AuthoredComponent> prefab{ { .Type = ResolveComponentTypeId<Spline>(), .Record = scene.Save() } };
    const std::span<const SplineKnot> knots = SplineKnotsOf(scene.Entities, scene.Track);
    SetSpline(scene.Entities, scene.Track, std::vector(knots.begin(), knots.end()), false);
    const JsonValue patch =
        CaptureEntityPatch(scene.Entities, scene.Track, prefab, { .Saved = true }, scene.Serializers, scene.Context);
    EXPECT_EQ(JsonStringify(patch), R"({"Spline":{"closed":null}})");

    EntityBuildPackage placement;
    const PackageEntityId track = placement.CreateEntity();
    (void)placement.SetSerializedComponent(track, ResolveComponentTypeId<Spline>(), *JsonParse(kBend));
    const EntityPatchOutcome outcome = ApplyEntityPatch(*placement.FindEntity(track), patch, scene.Serializers);
    EXPECT_TRUE(outcome.Misfit.empty() && outcome.Unknown.empty());
    SplineScene loaded;
    ASSERT_TRUE(loaded.Load(*placement.Entities()[track.Value].Find(ResolveComponentTypeId<Spline>())->SerializedJson));
    EXPECT_FALSE(SplineCurveOf(loaded.Entities, loaded.Track)->IsClosed());
    EXPECT_EQ(SplineKnotsOf(loaded.Entities, loaded.Track).size(), 3u);
}

TEST(Spline, SetAgainItsCurveIsTheNewOneAndTheOldKnotsAreLetGo)
{
    SplineScene scene;
    SetSpline(scene.Entities, scene.Track, LineOf(5.0f), false);
    EXPECT_FLOAT_EQ(scene.Length(), 5.0);
    SetSpline(scene.Entities, scene.Track, LineOf(8.0f), true);
    EXPECT_FLOAT_EQ(scene.Length(), 16.0) << "there and back";
    ASSERT_TRUE(scene.Load(*JsonParse(kBend)));
    EXPECT_GT(scene.Length(), 20.0);
    EXPECT_EQ(scene.ListsKept(), 1u);
}

TEST(Spline, ACopyKeepsItsOwnWhenTheFirstIsChanged)
{
    SplineScene scene;
    SetSpline(scene.Entities, scene.Track, LineOf(5.0f), false);
    const EntityId copy = scene.Entities.CreateEntity();
    scene.Entities.AddComponent(copy, *std::as_const(scene.Entities).TryGet<Spline>(scene.Track));
    SetSpline(scene.Entities, scene.Track, LineOf(9.0f), false);
    EXPECT_FLOAT_EQ(SplineCurveOf(scene.Entities, copy)->Length(), 5.0);
    EXPECT_EQ(scene.ListsKept(), 2u);
}

TEST(Spline, GoesWithItsEntityItsComponentAndItsZone)
{
    SplineScene scene;
    const StoragePartitionId zone{ 2 };
    const EntityId inZone = scene.Entities.CreateEntity(zone);
    const EntityId bare = scene.Entities.CreateEntity();
    for (const EntityId entity : { scene.Track, inZone, bare })
        SetSpline(scene.Entities, entity, LineOf(5.0f), false);
    scene.Entities.DestroyPartition(zone);
    EXPECT_EQ(SplineCurveOf(scene.Entities, inZone), nullptr);
    EXPECT_NE(SplineCurveOf(scene.Entities, bare), nullptr);
    scene.Entities.RemoveComponent<Spline>(bare);
    scene.Entities.DestroyEntity(scene.Track);
    EXPECT_EQ(scene.Entities.TryGetResource<SplineStore>()->CurveCount(), 0u);
    EXPECT_EQ(scene.ListsKept(), 0u);
}

TEST(Spline, APlacementThatChangesTheKnotsReplacesThemAllAndOneThatClosesItKeepsThem)
{
    SplineScene scene;
    const JsonValue prefab = *JsonParse(kBend);
    const auto placed = [&](std::string_view patch) {
        const JsonValue over = *JsonParse(patch);
        const CompositionLayerInput<JsonValue> base{ &prefab, "prefab", nullptr };
        CompositionReport report;
        const JsonValue composed = ComposeLayers<JsonValue>(&base, {}, { &over, "placement", nullptr },
                                                            { .Schema = scene.Serializer->CompositionSchema() }, report);
        EXPECT_TRUE(report.Diagnostics.empty());
        EXPECT_TRUE(scene.Load(composed));
        return SplineKnotsOf(scene.Entities, scene.Track).size();
    };
    EXPECT_EQ(placed(R"({"knots":[{"position":[0,0,0]},{"position":[0,0,-5]}]})"), 2u);
    EXPECT_FLOAT_EQ(scene.Length(), 10.0) << "still closed";
    EXPECT_EQ(placed(R"({"closed":false})"), 3u);
    EXPECT_FALSE(SplineCurveOf(scene.Entities, scene.Track)->IsClosed());
}
