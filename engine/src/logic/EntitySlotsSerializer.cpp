#include <logic/EntitySlotsSerializer.h>

#include <core/metadata/DataSchema.h>
#include <core/serialization/FourCC.h>
#include <ecs/World.h>
#include <logic/EntitySlots.h>
#include <world/serialization/TypedComponentSerializer.h>

#include <algorithm>
#include <utility>

namespace
{
constexpr std::string_view kSlots = "slots";
constexpr std::string_view kKey = "key";
constexpr std::string_view kEntities = "entities";

DataFieldSchema MakeEntitySlotsSchema()
{
    DataFieldSchema slots = MakeKeyedListRecordSchema(std::string(kSlots), std::string(kKey));
    DataFieldSchema entities = MakeDataField(DataFieldKind::Array, std::string(kEntities), {});
    entities.Children.push_back(MakeDataField(DataFieldKind::Entity, {}, {}));
    slots.Children.front().Children.front().Children.push_back(std::move(entities));
    return slots;
}

// By the identity it carries now, which may not be the one it was authored with.
bool WriteSlot(IWriteArchive& archive, const EntitySlot& slot, const World& world, SceneSerializationContext& context)
{
    archive.BeginObject(std::string_view{});
    archive.Field(kKey, std::string_view(slot.Key));
    archive.BeginArray(kEntities, slot.Entities.size());
    for (const PersistableRef& ref : slot.Entities)
    {
        const PersistableRef now = PersistableRefOf(world, ResolvePersistableRef(world, ref));
        if (!SceneFieldCodec<PersistableRef>::Save(archive, std::string_view{}, now.Target.IsValid() ? now : ref,
                                                   context))
            return false;
    }
    archive.End();
    archive.End();
    return archive.Ok();
}

bool ReadSlotEntities(IReadArchive& archive, EntitySlot& slot, SceneSerializationContext& context)
{
    std::size_t count = 0;
    archive.BeginArray(kEntities, count);
    if (count > kEntitySlotMost)
    {
        archive.MarkInvalidField(kEntities);
        return false;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        PersistableRef ref;
        if (!SceneFieldCodec<PersistableRef>::Load(archive, std::string_view{}, ref, context))
            return false;
        if (ref != PersistableRef{})
            slot.Entities.push_back(ref);
    }
    archive.End();
    return archive.Ok();
}

bool ReadSlot(IReadArchive& archive, std::vector<EntitySlot>& slots, SceneSerializationContext& context)
{
    EntitySlot slot;
    archive.BeginObject(std::string_view{});
    archive.Field(kKey, slot.Key);
    if (!IsValidStableKey(slot.Key) || FindEntitySlot(slots, slot.Key) != nullptr)
    {
        archive.MarkInvalidField(kKey);
        return false;
    }
    if (archive.HasField(kEntities) && !ReadSlotEntities(archive, slot, context))
        return false;
    archive.End();
    slots.push_back(std::move(slot));
    return archive.Ok();
}

// A binary archive holds no lists.
template <typename Archive>
bool HoldsLists(Archive& archive)
{
    if (!archive.IsText())
        archive.MarkInvalidField(kSlots);
    return archive.IsText();
}

class EntitySlotsSerializer final : public TypedComponentSerializer<EntitySlots>
{
public:
    std::string_view JsonKey() const override { return "EntitySlots"; }
    std::uint32_t BinaryChunkId() const override { return MakeFourCC('E', 'S', 'L', 'T'); }
    std::span<const RuntimeField> RuntimeFields() const override { return {}; }

    const DataFieldSchema* CompositionSchema() const override
    {
        static const DataFieldSchema schema = MakeEntitySlotsSchema();
        return &schema;
    }

    bool Save(IWriteArchive& archive, EntityId entity, const World& world,
              SceneSerializationContext& context) const override
    {
        if (!world.IsRegistered<EntitySlots>() || world.TryGet<EntitySlots>(entity) == nullptr)
            return true;
        if (!HoldsLists(archive))
            return false;
        const std::span<const EntitySlot> slots = EntitySlotsOf(world, entity);
        archive.BeginObject(std::string_view{});
        archive.BeginArray(kSlots, slots.size());
        for (const EntitySlot& slot : slots)
            if (!WriteSlot(archive, slot, world, context))
                return false;
        archive.End();
        archive.End();
        return archive.Ok();
    }

    bool SaveDefault(IWriteArchive& archive) const override
    {
        archive.BeginObject(std::string_view{});
        archive.BeginArray(kSlots, 0);
        archive.End();
        archive.End();
        return archive.Ok();
    }

    bool LoadIntoWorld(IReadArchive& archive, EntityId entity, World& world,
                       SceneSerializationContext& context) override
    {
        if (!HoldsLists(archive))
            return false;
        std::vector<EntitySlot> slots;
        std::size_t count = 0;
        archive.BeginObject(std::string_view{});
        if (archive.HasField(kSlots))
        {
            archive.BeginArray(kSlots, count);
            if (count > kEntitySlotCapacity)
            {
                archive.MarkInvalidField(kSlots);
                return false;
            }
            for (std::size_t i = 0; i < count; ++i)
                if (!ReadSlot(archive, slots, context))
                    return false;
            archive.End();
        }
        archive.End();
        return archive.Ok() && Place(world, entity, { .List = EntitySlotStoreOf(world).Lists().Make(slots) }, context);
    }
};
} // namespace

std::unique_ptr<IComponentSerializer> MakeEntitySlotsSerializer()
{
    return std::make_unique<EntitySlotsSerializer>();
}
