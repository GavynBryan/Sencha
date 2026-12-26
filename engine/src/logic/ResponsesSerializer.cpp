#include <logic/ResponsesSerializer.h>

#include <assets/runtime/AssetSystem.h>
#include <core/assets/AssetLease.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/FourCC.h>
#include <ecs/World.h>
#include <logic/ResponseMemory.h>
#include <logic/ResponseSet.h>
#include <logic/Responses.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/TypedComponentSerializer.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kBindingsKey = "bindings";
constexpr std::string_view kEnabledKey = "enabled";
constexpr std::string_view kConsumedKey = "consumed";
constexpr std::string_view kCoolingKey = "cooling";
constexpr std::string_view kWaitingKey = "waiting";

bool WriteBindings(IWriteArchive& archive, const JsonValue& bindings)
{
    archive.BeginObject(std::string_view{});
    archive.Subtree(kBindingsKey, bindings);
    archive.End();
    return archive.Ok();
}

JsonValue* BindingNamed(JsonValue& bindings, std::string_view key)
{
    if (!bindings.IsObject())
        return nullptr;
    for (auto& [name, binding] : bindings.AsObject())
        if (name == key && binding.IsObject())
            return &binding;
    return nullptr;
}

void SetMember(JsonValue& binding, std::string_view key, JsonValue value)
{
    for (auto& [name, member] : binding.AsObject())
        if (name == key)
        {
            member = std::move(value);
            return;
        }
    binding.AsObject().emplace_back(std::string(key), std::move(value));
}

JsonValue WithState(const JsonValue& authored, const ResponseSetStore& sets, const Responses& state,
                    const World& world, EntityId entity)
{
    JsonValue bindings = authored;
    const std::span<const ResponseBindingDesc> described = sets.Bindings(state.Set);
    const std::uint32_t startsDisabled = sets.StartsDisabled(state.Set);
    for (std::size_t i = 0; i < described.size(); ++i)
    {
        const std::uint32_t bit = 1u << i;
        JsonValue* binding = BindingNamed(bindings, described[i].Key);
        if (binding == nullptr)
            continue;
        if (((state.Disabled ^ startsDisabled) & bit) != 0)
            SetMember(*binding, kEnabledKey, JsonValue((state.Disabled & bit) == 0));
        if ((state.Consumed & bit) != 0)
            SetMember(*binding, kConsumedKey, JsonValue(true));
        if (state.Remembers == 0)
            continue;
        SavedResponseMemory remembered = SaveResponseMemory(world, entity, described[i].KeyHash);
        if (!remembered.Cooling.empty())
            SetMember(*binding, kCoolingKey, std::move(remembered.Cooling));
        if (!remembered.Waiting.empty())
            SetMember(*binding, kWaitingKey, std::move(remembered.Waiting));
    }
    return bindings;
}

struct BindingState
{
    std::string Key;
    bool Consumed = false;
    SavedResponseMemory Remembered;
};

// Takes member `key` out of `binding`; null when it has none.
JsonValue TakeMember(JsonValue& binding, std::string_view key)
{
    JsonValue::Object& members = binding.AsObject();
    const auto found =
        std::ranges::find(members, key, [](const auto& member) { return std::string_view(member.first); });
    if (found == members.end())
        return {};
    JsonValue taken = std::move(found->second);
    members.erase(found);
    return taken;
}

// One that is no list is a list of one, which its reader finds broken.
JsonValue::Array ListIn(JsonValue value)
{
    if (value.IsArray())
        return std::move(value.AsArray());
    return value.IsNull() ? JsonValue::Array{} : JsonValue::Array{ std::move(value) };
}

// Leaves the bindings as they were authored.
std::vector<BindingState> TakeStates(JsonValue& bindings)
{
    std::vector<BindingState> states;
    if (!bindings.IsObject())
        return states;
    for (auto& [name, binding] : bindings.AsObject())
    {
        if (!binding.IsObject())
            continue;
        const JsonValue consumed = TakeMember(binding, kConsumedKey);
        states.push_back({ .Key = name,
                           .Consumed = consumed.IsBool() && consumed.AsBool(),
                           .Remembered = { .Cooling = ListIn(TakeMember(binding, kCoolingKey)),
                                           .Waiting = ListIn(TakeMember(binding, kWaitingKey)) } });
    }
    return states;
}

class ResponsesSerializer final : public TypedComponentSerializer<Responses>
{
public:
    std::string_view JsonKey() const override { return "responses"; }
    std::uint32_t BinaryChunkId() const override { return MakeFourCC('R', 'S', 'P', 'N'); }

    std::span<const RuntimeField> RuntimeFields() const override { return {}; }
    std::optional<EditorVisual> GetEditorVisual() const override { return ComponentEditorVisual<Responses>::Value; }

    bool Save(IWriteArchive& archive, EntityId entity, const World& world,
              SceneSerializationContext& context) const override
    {
        const Responses* responses = world.IsRegistered<Responses>() ? world.TryGet<Responses>(entity) : nullptr;
        if (responses == nullptr)
            return true;
        const JsonValue* bindings = ResponseBindingsSource(world, entity);
        // A key this World never interned came from bytes copied out of another
        // World; saving it as empty would lose what was authored, so it fails.
        if (bindings == nullptr && responses->Set.IsValid())
        {
            context.Logging->GetLogger<SceneSerializationContext>().Error(
                "Responses: entity's bindings are not in this World's store; not saved");
            return false;
        }
        const ResponseDefinitions* definitions = world.TryGetResource<ResponseDefinitions>();
        if (context.Purpose == SceneRecordPurpose::Save && bindings != nullptr && definitions != nullptr
            && (responses->Consumed != 0 || responses->Remembers != 0
                || responses->Disabled != definitions->Sets.StartsDisabled(responses->Set)))
            return WriteBindings(archive, WithState(*bindings, definitions->Sets, *responses, world, entity));
        return WriteBindings(archive, bindings != nullptr ? *bindings : EmptyResponseBindings());
    }

    bool SaveDefault(IWriteArchive& archive) const override { return WriteBindings(archive, EmptyResponseBindings()); }

    bool SavedFormFromRowAlone(const void* row) const override
    {
        return static_cast<const Responses*>(row)->Remembers == 0;
    }

    bool LoadIntoWorld(IReadArchive& archive, EntityId entity, World& world,
                       SceneSerializationContext& context) override
    {
        JsonValue bindings = EmptyResponseBindings();
        archive.BeginObject(std::string_view{});
        if (archive.HasField(kBindingsKey))
            archive.Subtree(kBindingsKey, bindings);
        archive.End();
        if (!archive.Ok())
            return false;

        const std::vector<BindingState> states = TakeStates(bindings);
        ResponseDefinitions& definitions = ResponseDefinitionsOf(world);
        Responses responses{};
        responses.Set = definitions.Sets.Intern(bindings, definitions.Sequences);
        responses.Disabled = definitions.Sets.StartsDisabled(responses.Set);
        const std::span<const ResponseBindingDesc> described = definitions.Sets.Bindings(responses.Set);
        ResponseMemory& memory = ResponseMemoryOf(world);
        memory.Forget(entity);
        for (const BindingState& state : states)
        {
            const std::uint64_t key = ResponseKeyHash(state.Key);
            const int index = FindResponseBinding(described, key);
            if (index < 0)
                continue;
            if (state.Consumed)
                responses.Consumed |= 1u << static_cast<std::uint32_t>(index);
            const LoadedResponseMemory loaded = LoadResponseMemory(world, entity, key, state.Remembered);
            if (loaded.Any)
                responses.Remembers = 1;
            if (loaded.Broken)
                context.Logging->GetLogger<SceneSerializationContext>().Warn(
                    "Responses: some of what '{}' waited for or was cooling from does not read, and is forgotten", state.Key);
        }
        if (responses.Remembers != 0)
            memory.Remembering.push_back(entity);
        // What did not read is kept as authored and reported; the rest still loads.
        for (const std::string& error : definitions.Sets.Diagnostics(responses.Set))
            context.Logging->GetLogger<SceneSerializationContext>().Warn("Responses: {}", error);
        // Until the component takes its own hold.
        std::vector<AssetLease> loaded;
        if (context.Assets != nullptr)
            for (const AssetRef& named : definitions.Sets.NamedAssets(responses.Set))
                loaded.push_back(context.Assets->LoadNamed(named));
        return Place(world, entity, responses, context);
    }
};
} // namespace

std::unique_ptr<IComponentSerializer> MakeResponsesSerializer()
{
    return std::make_unique<ResponsesSerializer>();
}
