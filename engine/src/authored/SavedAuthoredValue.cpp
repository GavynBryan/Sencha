#include <authored/SavedAuthoredValue.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/identity/PersistableRef.h>

#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
// A JSON number is a double, which holds every whole number up to this one.
constexpr std::int64_t kWholeInJson = std::int64_t{ 1 } << 53;

JsonValue OneMember(std::string_view kind, JsonValue value)
{
    JsonValue::Object object;
    object.emplace_back(std::string(kind), std::move(value));
    return object;
}

JsonValue WholeNumber(std::int64_t value)
{
    if (value >= -kWholeInJson && value <= kWholeInJson)
        return static_cast<double>(value);
    return std::to_string(value);
}

std::optional<std::int64_t> ReadWholeNumber(const JsonValue& saved)
{
    if (saved.IsNumber())
        return static_cast<std::int64_t>(saved.AsNumber());
    if (!saved.IsString())
        return std::nullopt;
    const std::string& text = saved.AsString();
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        return std::nullopt;
    return value;
}

JsonValue AssetForm(std::string_view kind, const AssetRef& asset)
{
    JsonValue form = OneMember(kind, asset.Path);
    if (asset.Type != AssetType::Data)
        form.AsObject().emplace_back("type", std::string(AssetTypeToString(asset.Type)));
    if (asset.Id.IsValid())
        form.AsObject().emplace_back("id", AssetIdToString(asset.Id));
    return form;
}

std::optional<AssetRef> ReadAssetForm(const JsonValue& saved, const JsonValue& path)
{
    AssetRef asset{ .Type = AssetType::Data };
    if (!path.IsString())
        return std::nullopt;
    asset.Path = path.AsString();
    if (const JsonValue* type = saved.Find("type");
        type != nullptr && (!type->IsString() || !AssetTypeFromString(type->AsString(), asset.Type)))
        return std::nullopt;
    if (const JsonValue* id = saved.Find("id"); id != nullptr && id->IsString())
        asset.Id = AssetIdFromString(id->AsString()).value_or(AssetId{});
    return asset;
}

JsonValue EntityForm(PersistentEntityId identity)
{
    return OneMember("entity", identity.IsValid() ? PersistentEntityIdToString(identity) : std::string());
}

// What a World knows under a name.
JsonValue NamedForm(const AuthoredValue& value, const World& world)
{
    EntityId entity;
    PersistentEntityId identity;
    GameplayTagId tag;
    if (value.TryGetEntity(entity))
        return EntityForm(PersistableRefOf(world, entity).Target);
    if (value.TryGetPersistentEntity(identity))
        return EntityForm(identity);
    (void)value.TryGetTag(tag);
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    return OneMember("tag", tags != nullptr ? std::string(tags->GetName(tag)) : std::string());
}

JsonValue VectorForm(const AuthoredVectorValue& vector)
{
    JsonValue::Array components;
    for (std::uint8_t i = 0; i < vector.Length; ++i)
        components.emplace_back(vector.Components[i]);
    return OneMember("vector", std::move(components));
}

std::optional<AuthoredValue> ReadVector(const JsonValue& saved)
{
    AuthoredVectorValue vector;
    if (!saved.IsArray() || saved.AsArray().size() > vector.Components.size())
        return std::nullopt;
    vector.Length = static_cast<std::uint8_t>(saved.AsArray().size());
    for (std::uint8_t i = 0; i < vector.Length; ++i)
    {
        if (!saved.AsArray()[i].IsNumber())
            return std::nullopt;
        vector.Components[i] = saved.AsArray()[i].AsNumber();
    }
    return AuthoredValue::Vector(vector);
}

JsonValue PlainForm(const AuthoredValue& value)
{
    bool truth = false;
    std::int64_t whole = 0;
    double number = 0.0;
    std::string_view text;
    AuthoredVectorValue vector;
    switch (value.Kind())
    {
    case AuthoredValueKind::Bool: (void)value.TryGetBool(truth); return OneMember("bool", truth);
    case AuthoredValueKind::Int: (void)value.TryGetInt(whole); return OneMember("int", WholeNumber(whole));
    case AuthoredValueKind::Float: (void)value.TryGetFloat(number); return OneMember("float", number);
    case AuthoredValueKind::String: (void)value.TryGetString(text); return OneMember("text", std::string(text));
    case AuthoredValueKind::Enum: (void)value.TryGetEnum(text); return OneMember("choice", std::string(text));
    case AuthoredValueKind::Vector: (void)value.TryGetVector(vector); return VectorForm(vector);
    default: return JsonValue::Object{};
    }
}

JsonValue MembersForm(std::string_view kind, const AuthoredValue& value, const World& world)
{
    JsonValue::Array members;
    for (const AuthoredValue& member : value.Children())
        members.push_back(SavedFormOfValue(member, world));
    return OneMember(kind, std::move(members));
}

std::optional<std::vector<AuthoredValue>> ReadMembers(const JsonValue& saved, const World& world)
{
    if (!saved.IsArray())
        return std::nullopt;
    std::vector<AuthoredValue> members;
    for (const JsonValue& member : saved.AsArray())
    {
        std::optional<AuthoredValue> read = ValueFromSavedForm(member, world);
        if (!read)
            return std::nullopt;
        members.push_back(std::move(*read));
    }
    return members;
}

std::optional<AuthoredValue> ReadTag(const JsonValue& saved, const World& world)
{
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    if (!saved.IsString() || tags == nullptr)
        return std::nullopt;
    const GameplayTagId tag = tags->FindTag(saved.AsString());
    if (!tag.IsValid() && !saved.AsString().empty())
        return std::nullopt;
    return AuthoredValue::Tag(tag);
}

std::optional<AuthoredValue> ReadEntity(const JsonValue& saved)
{
    if (!saved.IsString())
        return std::nullopt;
    if (saved.AsString().empty())
        return AuthoredValue::Entity({});
    const std::optional<PersistentEntityId> identity = PersistentEntityIdFromString(saved.AsString());
    return identity ? std::optional(AuthoredValue::PersistentEntity(*identity)) : std::nullopt;
}

std::optional<AuthoredValue> ReadPlain(std::string_view kind, const JsonValue& value)
{
    if (kind == "bool" && value.IsBool())
        return AuthoredValue::Bool(value.AsBool());
    if (kind == "float" && value.IsNumber())
        return AuthoredValue::Float(value.AsNumber());
    if (kind == "text" && value.IsString())
        return AuthoredValue::String(value.AsString());
    if (kind == "choice" && value.IsString())
        return AuthoredValue::Enum(value.AsString());
    if (const std::optional<std::int64_t> whole = kind == "int" ? ReadWholeNumber(value) : std::nullopt)
        return AuthoredValue::Int(*whole);
    return std::nullopt;
}
} // namespace

JsonValue SavedFormOfValue(const AuthoredValue& value, const World& world)
{
    const AssetRef* asset = nullptr;
    switch (value.Kind())
    {
    case AuthoredValueKind::Record: return MembersForm("record", value, world);
    case AuthoredValueKind::Array: return MembersForm("list", value, world);
    case AuthoredValueKind::AssetRef: (void)value.TryGetAsset(asset); return AssetForm("asset", *asset);
    case AuthoredValueKind::DataAssetRef: (void)value.TryGetDataAsset(asset); return AssetForm("data", *asset);
    case AuthoredValueKind::GameplayTag:
    case AuthoredValueKind::Entity:
    case AuthoredValueKind::PersistentEntity: return NamedForm(value, world);
    default: return PlainForm(value);
    }
}

std::optional<AuthoredValue> ValueFromSavedForm(const JsonValue& saved, const World& world)
{
    if (!saved.IsObject())
        return std::nullopt;
    if (saved.AsObject().empty())
        return AuthoredValue{};
    const auto& [kind, value] = saved.AsObject().front();
    if (kind == "vector")
        return ReadVector(value);
    if (kind == "tag")
        return ReadTag(value, world);
    if (kind == "entity")
        return ReadEntity(value);
    if (kind == "asset" || kind == "data")
    {
        std::optional<AssetRef> asset = ReadAssetForm(saved, value);
        if (!asset)
            return std::nullopt;
        return kind == "data" ? AuthoredValue::DataAsset(std::move(*asset)) : AuthoredValue::Asset(std::move(*asset));
    }
    if (kind == "record" || kind == "list")
    {
        std::optional<std::vector<AuthoredValue>> members = ReadMembers(value, world);
        if (!members)
            return std::nullopt;
        return kind == "list" ? AuthoredValue::Array(std::move(*members)) : AuthoredValue::Record(std::move(*members));
    }
    return ReadPlain(kind, value);
}
