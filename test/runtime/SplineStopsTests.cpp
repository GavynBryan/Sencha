#include <core/composition/JsonComposition.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <spline/Spline.h>
#include <spline/SplineStops.h>
#include <spline/SplineStopsSerializer.h>
#include <world/registry/Registry.h>
#include <world/serialization/SceneSerializationContext.h>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string_view>
#include <vector>

// The named stops of a spline: what is written of them, and where each is along the curve.

namespace
{
constexpr std::string_view kFloors = R"({"stops":[{"key":"bottom","position":[0,0,0],"wait":0},
                                                  {"key":"top","position":[1,0,-8],"wait":2}]})";

struct StopsScene
{
    LoggingProvider Logging;
    Registry Scene;
    World& Entities = Scene.Components;
    SceneSerializationContext Context{ Logging };
    std::unique_ptr<IComponentSerializer> Serializer = MakeSplineStopsSerializer();
    EntityId Track;

    StopsScene()
    {
        Entities.RegisterComponent<Spline>();
        Entities.RegisterComponent<SplineStops>();
        Track = Entities.CreateEntity();
        Draw(10.0f);
    }

    void Draw(float metres)
    {
        SetSpline(Entities, Track, std::vector<SplineKnot>{ {}, { .Position = Vec3d(0, 0, -metres) } }, false);
    }

    bool Load(const JsonValue& json)
    {
        JsonReadArchive archive(json);
        return Serializer->LoadIntoWorld(archive, Track, Entities, Context);
    }

    JsonValue Save()
    {
        JsonWriteArchive archive;
        EXPECT_TRUE(Serializer->Save(archive, Track, Entities, Context));
        return archive.TakeValue();
    }

    // To the millimetre.
    [[nodiscard]] std::vector<double> Distances()
    {
        std::vector<double> distances;
        for (const SplineStopPlace& place : SplineStopStoreOf(Entities).PlacesOf(Entities, Track))
            distances.push_back(std::round(place.Distance * 1000.0) / 1000.0);
        return distances;
    }
};
} // namespace

TEST(SplineStops, AreTheSameAfterASaveAndALoad)
{
    StopsScene first;
    ASSERT_TRUE(first.Load(*JsonParse(kFloors)));
    StopsScene second;
    ASSERT_TRUE(second.Load(first.Save()));
    const std::span<const SplineStop> stops = SplineStopsOf(second.Entities, second.Track);
    ASSERT_EQ(stops.size(), 2u);
    EXPECT_EQ(stops[1], (SplineStop{ .Key = "top", .Position = Vec3d(1, 0, -8), .WaitSeconds = 2.0f }));
    EXPECT_EQ(JsonStringify(second.Save()), JsonStringify(first.Save()));
}

TEST(SplineStops, OneWithNoNameATakenOneOrNoPlaceIsRefused)
{
    for (const std::string_view form : { R"({"stops":[{"position":[0,0,0]}]})", R"({"stops":[{"key":"a floor","position":[0,0,0]}]})",
                                         R"({"stops":[{"key":"a","position":[0,0,0]},{"key":"a","position":[1,0,0]}]})",
                                         R"({"stops":[{"key":"a"}]})", R"({"stops":[{"key":"a","position":[0,0,0],"wait":-1}]})",
                                         R"({"stops":[{"key":"a","position":[1e39,0,0]}]})", R"({"stops":{}})" })
    {
        StopsScene scene;
        EXPECT_FALSE(scene.Load(*JsonParse(form))) << form;
        EXPECT_TRUE(SplineStopsOf(scene.Entities, scene.Track).empty()) << form;
    }
}

TEST(SplineStops, AreWhereTheCurvePassesNearestHoweverEitherIsChanged)
{
    StopsScene scene;
    ASSERT_TRUE(scene.Load(*JsonParse(kFloors)));
    EXPECT_EQ(scene.Distances(), (std::vector<double>{ 0.0, 8.0 }));
    scene.Draw(5.0f);
    EXPECT_EQ(scene.Distances(), (std::vector<double>{ 0.0, 5.0 })) << "past the end is the end";
    SetSplineStops(scene.Entities, scene.Track, std::vector<SplineStop>{ { .Key = "only", .Position = Vec3d(0, 3, -2) } });
    EXPECT_EQ(scene.Distances(), std::vector<double>{ 2.0 });
    scene.Entities.RemoveComponent<Spline>(scene.Track);
    EXPECT_TRUE(scene.Distances().empty());
    scene.Draw(1.0f);
    EXPECT_EQ(scene.Distances(), std::vector<double>{ 1.0 });
    scene.Entities.DestroyEntity(scene.Track);
    EXPECT_TRUE(scene.Distances().empty());
    EXPECT_EQ(SplineStopStoreOf(scene.Entities).Lists().Stats().Live, 0u);
}

TEST(SplineStops, APlacementChangesOneStopAndKeepsTheOthers)
{
    StopsScene scene;
    const JsonValue prefab = *JsonParse(kFloors);
    const JsonValue over = *JsonParse(R"({"stops":{"top":{"wait":5}}})");
    const CompositionLayerInput<JsonValue> base{ &prefab, "prefab", nullptr };
    CompositionReport report;
    const JsonValue composed = ComposeLayers<JsonValue>(&base, {}, { &over, "placement", nullptr },
                                                        { .Schema = scene.Serializer->CompositionSchema() }, report);
    EXPECT_TRUE(report.Diagnostics.empty());
    ASSERT_TRUE(scene.Load(composed));
    const std::span<const SplineStop> stops = SplineStopsOf(scene.Entities, scene.Track);
    ASSERT_EQ(stops.size(), 2u);
    EXPECT_EQ(stops[1], (SplineStop{ .Key = "top", .Position = Vec3d(1, 0, -8), .WaitSeconds = 5.0f }));
}
