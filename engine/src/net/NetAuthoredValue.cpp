#include <net/NetAuthoredValue.h>

#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <bit>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
// The first byte of each argument, so the numbers are wire format.
enum class WireValue : std::uint8_t
{
    None = 0,
    Bool = 1,
    Int = 2,
    Float = 3,
    String = 4,
    Enum = 5,
    Vector = 6,
    Asset = 7,
    DataAsset = 8,
    Tag = 9,
    Entity = 10,
    PersistentEntity = 11,
    List = 12,
    Record = 13,
};

void WriteKind(NetWriter& writer, WireValue kind)
{
    writer.WriteU8(static_cast<std::uint8_t>(kind));
}

void WriteNumber(NetWriter& writer, double value)
{
    writer.WriteU64(std::bit_cast<std::uint64_t>(value));
}

void WriteText(NetWriter& writer, WireValue kind, std::string_view text)
{
    WriteKind(writer, kind);
    writer.WriteString(text, kNetMaxValueTextBytes);
}

void WriteAsset(NetWriter& writer, WireValue kind, const AssetRef& asset)
{
    WriteText(writer, kind, asset.Path);
    writer.WriteU16(static_cast<std::uint16_t>(asset.Type));
}

void WriteVector(NetWriter& writer, const AuthoredVectorValue& vector)
{
    WriteKind(writer, WireValue::Vector);
    writer.WriteU8(vector.Length);
    for (std::size_t i = 0; i < vector.Length; ++i)
        WriteNumber(writer, vector.Components[i]);
}

NetEncodeResult WriteTag(NetWriter& writer, const NetWireNames& names, GameplayTagId tag)
{
    const std::uint32_t key = names.Tags != nullptr ? names.Tags->WireKey(tag) : 0;
    WriteKind(writer, WireValue::Tag);
    writer.WriteU32(key);
    return key != 0 ? NetEncodeResult::Ok : NetEncodeResult::Unsendable;
}

NetEncodeResult WriteNothingOrRefuse(NetWriter& writer, bool omitUnreplicated)
{
    if (!omitUnreplicated)
        return NetEncodeResult::Unsendable;
    WriteKind(writer, WireValue::None);
    return NetEncodeResult::Ok;
}

NetEncodeResult WriteEntity(NetWriter& writer, const NetWireNames& names, EntityId entity, bool omitUnreplicated)
{
    const NetEntityId id = names.IdOf ? names.IdOf(entity) : NetEntityId{};
    if (id.IsValid() || !entity.IsValid())
    {
        WriteKind(writer, WireValue::Entity);
        writer.WriteU64(id.Value);
        return NetEncodeResult::Ok;
    }
    if (names.WillBeNamed && names.WillBeNamed(entity))
        return NetEncodeResult::Unnamed;
    return WriteNothingOrRefuse(writer, omitUnreplicated);
}

NetEncodeResult WritePersistentEntity(NetWriter& writer, const NetWireNames& names, PersistentEntityId identity,
                                      bool omitUnreplicated)
{
    if (!IsAuthoredPersistentEntityId(identity))
    {
        const FoundEntity found = names.Find ? names.Find(identity) : FoundEntity{ .Presence = EntityPresence::Away };
        return found.Presence == EntityPresence::Away ? WriteNothingOrRefuse(writer, omitUnreplicated)
                                                      : WriteEntity(writer, names, found.Entity, omitUnreplicated);
    }
    WriteKind(writer, WireValue::PersistentEntity);
    writer.WriteU64(identity.Value);
    return NetEncodeResult::Ok;
}

NetEncodeResult WriteReferenceOrRefuse(NetWriter& writer, const NetWireNames& names, const AuthoredValue& value,
                                     bool omitUnreplicated)
{
    const AssetRef* asset = nullptr;
    GameplayTagId tag;
    EntityId entity;
    PersistentEntityId identity;
    if (value.TryGetAsset(asset))
        WriteAsset(writer, WireValue::Asset, *asset);
    else if (value.TryGetDataAsset(asset))
        WriteAsset(writer, WireValue::DataAsset, *asset);
    else if (value.TryGetTag(tag))
        return WriteTag(writer, names, tag);
    else if (value.TryGetEntity(entity))
        return WriteEntity(writer, names, entity, omitUnreplicated);
    else if (value.TryGetPersistentEntity(identity))
        return WritePersistentEntity(writer, names, identity, omitUnreplicated);
    else
        return NetEncodeResult::Unsendable;
    return NetEncodeResult::Ok;
}

NetEncodeResult WriteValue(NetWriter& writer, const NetWireNames& names, const AuthoredValue& value,
                           bool omitUnreplicated, std::uint8_t depth);

NetEncodeResult WriteNested(NetWriter& writer, const NetWireNames& names, const AuthoredValue& value,
                            bool omitUnreplicated, std::uint8_t depth)
{
    const std::span<const AuthoredValue> elements = value.Children();
    if (elements.size() > kNetMaxValueElements || depth == kNetMaxValueDepth)
        return NetEncodeResult::OverLimit;
    WriteKind(writer, value.Kind() == AuthoredValueKind::Array ? WireValue::List : WireValue::Record);
    writer.WriteU8(static_cast<std::uint8_t>(elements.size()));
    for (const AuthoredValue& element : elements)
        if (const NetEncodeResult wrote = WriteValue(writer, names, element, omitUnreplicated, static_cast<std::uint8_t>(depth + 1));
            wrote != NetEncodeResult::Ok)
            return wrote;
    return NetEncodeResult::Ok;
}

NetEncodeResult WriteValue(NetWriter& writer, const NetWireNames& names, const AuthoredValue& value,
                           bool omitUnreplicated, std::uint8_t depth)
{
    bool flag = false;
    std::int64_t whole = 0;
    double number = 0.0;
    std::string_view text;
    AuthoredVectorValue vector;
    if (value.IsNone())
        WriteKind(writer, WireValue::None);
    else if (value.TryGetBool(flag))
    {
        WriteKind(writer, WireValue::Bool);
        writer.WriteU8(flag ? 1 : 0);
    }
    else if (value.TryGetInt(whole))
    {
        WriteKind(writer, WireValue::Int);
        writer.WriteU64(static_cast<std::uint64_t>(whole));
    }
    else if (value.TryGetFloat(number))
    {
        WriteKind(writer, WireValue::Float);
        WriteNumber(writer, number);
    }
    else if (value.TryGetString(text))
        WriteText(writer, WireValue::String, text);
    else if (value.TryGetEnum(text))
        WriteText(writer, WireValue::Enum, text);
    else if (value.TryGetVector(vector))
        WriteVector(writer, vector);
    else if (value.Kind() == AuthoredValueKind::Array || value.Kind() == AuthoredValueKind::Record)
        return WriteNested(writer, names, value, omitUnreplicated, depth);
    else
        return WriteReferenceOrRefuse(writer, names, value, omitUnreplicated);
    return NetEncodeResult::Ok;
}

bool ReadNumber(NetReader& reader, double& out)
{
    std::uint64_t bits = 0;
    if (!reader.ReadU64(bits))
        return false;
    out = std::bit_cast<double>(bits);
    return true;
}

NetDecodeResult ReadText(NetReader& reader, WireValue kind, AuthoredValue& out)
{
    std::string text;
    if (!reader.ReadString(text, kNetMaxValueTextBytes))
        return NetDecodeResult::Malformed;
    out = kind == WireValue::Enum ? AuthoredValue::Enum(std::move(text)) : AuthoredValue::String(std::move(text));
    return NetDecodeResult::Ok;
}

NetDecodeResult ReadAsset(NetReader& reader, WireValue kind, AuthoredValue& out)
{
    AssetRef asset;
    std::uint16_t type = 0;
    if (!reader.ReadString(asset.Path, kNetMaxValueTextBytes) || !reader.ReadU16(type)
        || (type != 0 && !AssetTypeFromNumber(type, asset.Type)))
        return NetDecodeResult::Malformed;
    out = kind == WireValue::DataAsset ? AuthoredValue::DataAsset(std::move(asset)) : AuthoredValue::Asset(std::move(asset));
    return NetDecodeResult::Ok;
}

NetDecodeResult ReadVector(NetReader& reader, AuthoredValue& out)
{
    AuthoredVectorValue vector;
    if (!reader.ReadU8(vector.Length) || vector.Length > vector.Components.size())
        return NetDecodeResult::Malformed;
    for (std::size_t i = 0; i < vector.Length; ++i)
        if (!ReadNumber(reader, vector.Components[i]))
            return NetDecodeResult::Malformed;
    out = AuthoredValue::Vector(vector);
    return NetDecodeResult::Ok;
}

NetDecodeResult ReadTag(NetReader& reader, const NetWireNames& names, AuthoredValue& out)
{
    std::uint32_t key = 0;
    if (!reader.ReadU32(key))
        return NetDecodeResult::Malformed;
    const GameplayTagId tag = names.Tags != nullptr ? names.Tags->FindByWireKey(key) : GameplayTagId{};
    out = AuthoredValue::Tag(tag);
    return tag.IsValid() ? NetDecodeResult::Ok : NetDecodeResult::Unknown;
}

NetDecodeResult ReadEntity(NetReader& reader, const NetWireNames& names, AuthoredValue& out)
{
    NetEntityId id;
    if (!reader.ReadU64(id.Value))
        return NetDecodeResult::Malformed;
    const EntityId entity = id.IsValid() && names.EntityOf ? names.EntityOf(id) : EntityId{};
    out = AuthoredValue::Entity(entity);
    return entity.IsValid() || !id.IsValid() ? NetDecodeResult::Ok : NetDecodeResult::Absent;
}

NetDecodeResult ReadPersistentEntity(NetReader& reader, AuthoredValue& out)
{
    PersistentEntityId placed;
    if (!reader.ReadU64(placed.Value) || !IsAuthoredPersistentEntityId(placed))
        return NetDecodeResult::Malformed;
    out = AuthoredValue::PersistentEntity(placed);
    return NetDecodeResult::Ok;
}

NetDecodeResult ReadScalar(NetReader& reader, WireValue kind, AuthoredValue& out)
{
    std::uint8_t flag = 0;
    std::uint64_t whole = 0;
    double number = 0.0;
    if (kind == WireValue::Bool)
    {
        if (!reader.ReadU8(flag) || flag > 1)
            return NetDecodeResult::Malformed;
        out = AuthoredValue::Bool(flag != 0);
    }
    else if (kind == WireValue::Int)
    {
        if (!reader.ReadU64(whole))
            return NetDecodeResult::Malformed;
        out = AuthoredValue::Int(static_cast<std::int64_t>(whole));
    }
    else
    {
        if (!ReadNumber(reader, number))
            return NetDecodeResult::Malformed;
        out = AuthoredValue::Float(number);
    }
    return NetDecodeResult::Ok;
}

NetDecodeResult ReadReference(NetReader& reader, const NetWireNames& names, WireValue kind, AuthoredValue& out)
{
    switch (kind)
    {
    case WireValue::Asset:
    case WireValue::DataAsset: return ReadAsset(reader, kind, out);
    case WireValue::Tag: return ReadTag(reader, names, out);
    case WireValue::Entity: return ReadEntity(reader, names, out);
    case WireValue::PersistentEntity: return ReadPersistentEntity(reader, out);
    default: return NetDecodeResult::Malformed;
    }
}

NetDecodeResult ReadValue(NetReader& reader, const NetWireNames& names, std::uint8_t depth, AuthoredValue& out);

NetDecodeResult ReadNested(NetReader& reader, const NetWireNames& names, WireValue kind, std::uint8_t depth,
                           AuthoredValue& out)
{
    std::uint8_t count = 0;
    if (!reader.ReadU8(count) || count > kNetMaxValueElements || count > reader.Remaining()
        || depth == kNetMaxValueDepth)
        return NetDecodeResult::Malformed;
    std::vector<AuthoredValue> elements(count);
    NetDecodeResult overall = NetDecodeResult::Ok;
    for (AuthoredValue& element : elements)
    {
        overall = std::max(overall, ReadValue(reader, names, static_cast<std::uint8_t>(depth + 1), element));
        if (overall == NetDecodeResult::Malformed)
            return overall;
    }
    out = kind == WireValue::List ? AuthoredValue::Array(std::move(elements)) : AuthoredValue::Record(std::move(elements));
    return overall;
}

NetDecodeResult ReadValue(NetReader& reader, const NetWireNames& names, std::uint8_t depth, AuthoredValue& out)
{
    std::uint8_t raw = 0;
    if (!reader.ReadU8(raw))
        return NetDecodeResult::Malformed;
    const auto kind = static_cast<WireValue>(raw);
    switch (kind)
    {
    case WireValue::None: out = AuthoredValue{}; return NetDecodeResult::Ok;
    case WireValue::Bool:
    case WireValue::Int:
    case WireValue::Float: return ReadScalar(reader, kind, out);
    case WireValue::String:
    case WireValue::Enum: return ReadText(reader, kind, out);
    case WireValue::Vector: return ReadVector(reader, out);
    case WireValue::List:
    case WireValue::Record: return ReadNested(reader, names, kind, depth, out);
    default: return ReadReference(reader, names, kind, out);
    }
}
} // namespace

NetEncodeResult NetWriteAuthoredValue(NetWriter& writer, const NetWireNames& names, const AuthoredValue& value,
                                      bool omitUnreplicated)
{
    const NetEncodeResult wrote = WriteValue(writer, names, value, omitUnreplicated, 0);
    return wrote == NetEncodeResult::Ok && writer.Overflowed() ? NetEncodeResult::OverLimit : wrote;
}

NetDecodeResult NetReadAuthoredValue(NetReader& reader, const NetWireNames& names, AuthoredValue& out)
{
    return ReadValue(reader, names, 0, out);
}
