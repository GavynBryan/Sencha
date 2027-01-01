#include <spline/SplineStopsSerializer.h>

#include <core/metadata/DataSchema.h>
#include <core/serialization/Archive.h>
#include <core/serialization/FourCC.h>
#include <ecs/World.h>
#include <math/MathSchemas.h>
#include <spline/SplineStops.h>
#include <world/serialization/TypedComponentSerializer.h>

#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kStops = "stops";
constexpr std::string_view kKey = "key";
constexpr std::string_view kPosition = "position";
constexpr std::string_view kWait = "wait";

DataFieldSchema MakeSplineStopsSchema()
{
    DataFieldSchema position = MakeDataField(DataFieldKind::Vector, std::string(kPosition), {});
    position.VectorLength = 3;
    DataFieldSchema stops = MakeKeyedListRecordSchema(std::string(kStops), std::string(kKey));
    DataFieldSchema& stop = stops.Children.front().Children.front();
    stop.Children.push_back(std::move(position));
    stop.Children.push_back(MakeOptionalDataField(DataFieldKind::Float, std::string(kWait), {}));
    return stops;
}

bool WriteStops(IWriteArchive& archive, std::span<const SplineStop> stops)
{
    archive.BeginObject(std::string_view{});
    archive.BeginArray(kStops, stops.size());
    for (const SplineStop& stop : stops)
    {
        archive.BeginObject(std::string_view{});
        archive.Field(kKey, std::string_view(stop.Key));
        WriteArchiveValue(archive, kPosition, stop.Position);
        WriteArchiveValue(archive, kWait, stop.WaitSeconds);
        archive.End();
    }
    archive.End();
    archive.End();
    return archive.Ok();
}

SplineStop ReadStop(IReadArchive& archive)
{
    SplineStop stop;
    archive.BeginObject(std::string_view{});
    archive.Field(kKey, stop.Key);
    ReadArchiveValue(archive, kPosition, stop.Position);
    if (archive.HasField(kWait))
        ReadArchiveValue(archive, kWait, stop.WaitSeconds);
    archive.End();
    return stop;
}

std::vector<SplineStop> ReadStops(IReadArchive& archive)
{
    std::vector<SplineStop> stops;
    archive.BeginObject(std::string_view{});
    if (archive.HasField(kStops))
    {
        std::size_t count = 0;
        archive.BeginArray(kStops, count);
        for (std::size_t i = 0; i < count && archive.Ok(); ++i)
        {
            SplineStop stop = ReadStop(archive);
            if (!IsUsableStop(stop) || FindSplineStop(stops, stop.Key))
                archive.MarkInvalidField(kStops);
            stops.push_back(std::move(stop));
        }
        archive.End();
    }
    archive.End();
    return stops;
}

class SplineStopsSerializer final : public TypedComponentSerializer<SplineStops>
{
public:
    std::string_view JsonKey() const override { return "SplineStops"; }
    std::uint32_t BinaryChunkId() const override { return MakeFourCC('S', 'P', 'L', 'S'); }
    std::span<const RuntimeField> RuntimeFields() const override { return {}; }

    const DataFieldSchema* CompositionSchema() const override
    {
        static const DataFieldSchema schema = MakeSplineStopsSchema();
        return &schema;
    }

    bool Save(IWriteArchive& archive, EntityId entity, const World& world, SceneSerializationContext&) const override
    {
        if (world.TryGetIfRegistered<SplineStops>(entity) == nullptr)
            return true;
        return HoldsLists(archive, kStops) && WriteStops(archive, SplineStopsOf(world, entity));
    }

    bool SaveDefault(IWriteArchive& archive) const override { return WriteStops(archive, {}); }

    bool LoadIntoWorld(IReadArchive& archive, EntityId entity, World& world,
                       SceneSerializationContext& context) override
    {
        if (!HoldsLists(archive, kStops))
            return false;
        const std::vector<SplineStop> stops = ReadStops(archive);
        if (!archive.Ok())
            return false;
        SplineStopLists& lists = SplineStopStoreOf(world).Lists();
        const bool placed = Place(world, entity, { .List = lists.Make(stops) }, context);
        lists.DropUnreferenced();
        return placed;
    }
};
} // namespace

std::unique_ptr<IComponentSerializer> MakeSplineStopsSerializer()
{
    return std::make_unique<SplineStopsSerializer>();
}
