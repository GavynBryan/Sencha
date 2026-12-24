#include <logic/graph/LogicGraphSerializer.h>

#include <authored/AuthoredParameterArchive.h>
#include <ecs/World.h>
#include <logic/graph/LogicGraph.h>
#include <world/serialization/ComponentSerializer.h>

#include <vector>

namespace
{
constexpr std::string_view kParameters = "parameters";

class LogicGraphSerializer final : public ComponentSerializer<LogicGraph>
{
public:
    const DataFieldSchema* CompositionSchema() const override
    {
        static const DataFieldSchema schema = [] {
            DataFieldSchema record = MakeDataField(DataFieldKind::Record, {}, {});
            record.Children.push_back(AuthoredParameterValuesComposition(kParameters));
            return record;
        }();
        return &schema;
    }

    bool SavedFormFromRowAlone() const override { return false; }

    bool Save(IWriteArchive& archive, EntityId entity, const World& world,
              SceneSerializationContext& context) const override
    {
        const LogicGraph* graph = world.TryGetIfRegistered<LogicGraph>(entity);
        if (graph == nullptr)
            return true;
        archive.BeginObject(std::string_view{});
        const bool wrote = SceneComponentSerialization::SaveField(archive, *graph, GraphField(), &world, context);
        WriteAuthoredParameterValues(archive, kParameters, LogicGraphSettingsOf(world, *graph));
        archive.End();
        return wrote && archive.Ok();
    }

    bool LoadIntoWorld(IReadArchive& archive, EntityId entity, World& world,
                       SceneSerializationContext& context) override
    {
        LogicGraph graph;
        std::vector<AuthoredParameterValue> settings;
        archive.BeginObject(std::string_view{});
        bool read = SceneComponentSerialization::LoadField(archive, graph, GraphField(), &world, context);
        ReadAuthoredParameterValues(archive, kParameters, settings);
        archive.End();
        read = read && archive.Ok();
        if (read)
        {
            graph.Settings = LogicGraphPlacementsOf(world).Settings.Make(settings);
            if (world.HasComponent<LogicGraph>(entity))
                read = world.InitializeComponent<LogicGraph>(entity, graph);
            else
                world.AddComponent<LogicGraph>(entity, graph);
        }
        // The entity's row took a reference of its own.
        SceneComponentSerialization::ReleaseFields(graph, context);
        return read;
    }

private:
    static const auto& GraphField()
    {
        static const auto fields = TypeSchema<LogicGraph>::Fields();
        return std::get<0>(fields);
    }
};
} // namespace

std::unique_ptr<IComponentSerializer> MakeLogicGraphSerializer()
{
    return std::make_unique<LogicGraphSerializer>();
}
