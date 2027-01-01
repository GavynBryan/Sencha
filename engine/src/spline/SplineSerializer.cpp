#include <spline/SplineSerializer.h>

#include <core/metadata/DataSchema.h>
#include <core/serialization/Archive.h>
#include <core/serialization/FourCC.h>
#include <ecs/World.h>
#include <math/MathSchemas.h>
#include <spline/Spline.h>
#include <world/serialization/TypedComponentSerializer.h>

#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kClosed = "closed";
constexpr std::string_view kKnots = "knots";
constexpr std::string_view kPosition = "position";
constexpr std::string_view kArrive = "arrive";
constexpr std::string_view kLeave = "leave";
constexpr std::string_view kRoll = "roll";

DataFieldSchema MakePlaceField(std::string_view key, bool required)
{
    DataFieldSchema field = MakeDataField(DataFieldKind::Vector, std::string(key), {});
    field.VectorLength = 3;
    field.Required = required;
    return field;
}

// The knots have no merge key: two lists of them merged would be a curve nobody drew.
DataFieldSchema MakeSplineSchema()
{
    DataFieldSchema knot = MakeDataField(DataFieldKind::Record, {}, {});
    knot.Children.push_back(MakePlaceField(kPosition, true));
    knot.Children.push_back(MakePlaceField(kArrive, false));
    knot.Children.push_back(MakePlaceField(kLeave, false));
    knot.Children.push_back(MakeOptionalDataField(DataFieldKind::Float, std::string(kRoll), {}));
    DataFieldSchema knots = MakeDataField(DataFieldKind::Array, std::string(kKnots), {});
    knots.Children.push_back(std::move(knot));
    DataFieldSchema spline = MakeDataField(DataFieldKind::Record, {}, {});
    spline.Children.push_back(MakeOptionalDataField(DataFieldKind::Bool, std::string(kClosed), {}));
    spline.Children.push_back(std::move(knots));
    return spline;
}

template <typename T>
void WriteUnless(IWriteArchive& archive, std::string_view key, const T& value, const T& nothing)
{
    if (value != nothing)
        WriteArchiveValue(archive, key, value);
}

template <typename T>
void ReadIfWritten(IReadArchive& archive, std::string_view key, T& value)
{
    if (archive.HasField(key))
        ReadArchiveValue(archive, key, value);
}

void WriteKnot(IWriteArchive& archive, const SplineKnot& knot)
{
    archive.BeginObject(std::string_view{});
    WriteArchiveValue(archive, kPosition, knot.Position);
    WriteUnless(archive, kArrive, knot.Arrive, Vec3d::Zero());
    WriteUnless(archive, kLeave, knot.Leave, Vec3d::Zero());
    WriteUnless(archive, kRoll, knot.RollDegrees, 0.0f);
    archive.End();
}

SplineKnot ReadKnot(IReadArchive& archive)
{
    SplineKnot knot;
    archive.BeginObject(std::string_view{});
    ReadArchiveValue(archive, kPosition, knot.Position);
    ReadIfWritten(archive, kArrive, knot.Arrive);
    ReadIfWritten(archive, kLeave, knot.Leave);
    ReadIfWritten(archive, kRoll, knot.RollDegrees);
    archive.End();
    return knot;
}

// A binary archive holds no lists.
template <typename Archive>
bool HoldsLists(Archive& archive)
{
    if (!archive.IsText())
        archive.MarkInvalidField(kKnots);
    return archive.IsText();
}

bool WriteSpline(IWriteArchive& archive, std::span<const SplineKnot> knots, bool closed)
{
    archive.BeginObject(std::string_view{});
    WriteUnless(archive, kClosed, closed, false);
    archive.BeginArray(kKnots, knots.size());
    for (const SplineKnot& knot : knots)
        WriteKnot(archive, knot);
    archive.End();
    archive.End();
    return archive.Ok();
}

class SplineSerializer final : public TypedComponentSerializer<Spline>
{
public:
    std::string_view JsonKey() const override { return "Spline"; }
    std::uint32_t BinaryChunkId() const override { return MakeFourCC('S', 'P', 'L', 'N'); }
    std::span<const RuntimeField> RuntimeFields() const override { return {}; }

    const DataFieldSchema* CompositionSchema() const override
    {
        static const DataFieldSchema schema = MakeSplineSchema();
        return &schema;
    }

    bool Save(IWriteArchive& archive, EntityId entity, const World& world, SceneSerializationContext&) const override
    {
        const Spline* spline = world.TryGetIfRegistered<Spline>(entity);
        if (spline == nullptr)
            return true;
        return HoldsLists(archive) && WriteSpline(archive, SplineKnotsOf(world, entity), spline->Closed);
    }

    bool SaveDefault(IWriteArchive& archive) const override { return WriteSpline(archive, {}, false); }

    bool LoadIntoWorld(IReadArchive& archive, EntityId entity, World& world,
                       SceneSerializationContext& context) override
    {
        if (!HoldsLists(archive))
            return false;
        std::vector<SplineKnot> knots;
        bool closed = false;
        archive.BeginObject(std::string_view{});
        ReadIfWritten(archive, kClosed, closed);
        if (archive.HasField(kKnots))
        {
            std::size_t count = 0;
            archive.BeginArray(kKnots, count);
            for (std::size_t knot = 0; knot < count && archive.Ok(); ++knot)
                knots.push_back(ReadKnot(archive));
            archive.End();
        }
        archive.End();
        if (!archive.Ok())
            return false;
        SplineKnotLists& lists = SplineStoreOf(world).Lists();
        const bool placed = Place(world, entity, { .Knots = lists.Make(knots), .Closed = closed }, context);
        lists.DropUnreferenced();
        return placed;
    }
};
} // namespace

std::unique_ptr<IComponentSerializer> MakeSplineSerializer()
{
    return std::make_unique<SplineSerializer>();
}
