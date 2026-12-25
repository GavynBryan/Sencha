#include <net/NetCosmeticVerb.h>

#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetChannel.h>
#include <net/NetGravityFrame.h>

#include <bit>
#include <optional>
#include <utility>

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
};

// The byte that counts the arguments, and whose highest bit says that a gravity frame follows them.
constexpr std::uint8_t kHasGravityFrame = 0x80;
constexpr std::uint8_t kArgumentCountMask = 0x7F;
static_assert(kNetMaxVerbArguments <= kArgumentCountMask);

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
    writer.WriteString(text, kNetMaxVerbTextBytes);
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

NetVerbEncode WriteTag(NetWriter& writer, const NetVerbNames& names, GameplayTagId tag)
{
    const std::uint32_t key = names.Tags != nullptr ? names.Tags->WireKey(tag) : 0;
    WriteKind(writer, WireValue::Tag);
    writer.WriteU32(key);
    return key != 0 ? NetVerbEncode::Ok : NetVerbEncode::Unsendable;
}

NetVerbEncode WriteEntity(NetWriter& writer, const NetVerbNames& names, EntityId entity, const DataFieldSchema& field)
{
    const NetEntityId id = names.IdOf ? names.IdOf(entity) : NetEntityId{};
    if (id.IsValid())
    {
        WriteKind(writer, WireValue::Entity);
        writer.WriteU64(id.Value);
        return NetVerbEncode::Ok;
    }
    if (names.WillBeNamed && names.WillBeNamed(entity))
        return NetVerbEncode::Unnamed;
    if (!field.Reference.OmitUnreplicated)
        return NetVerbEncode::Unsendable;
    WriteKind(writer, WireValue::None);
    return NetVerbEncode::Ok;
}

NetVerbEncode WriteReferenceOrRefuse(NetWriter& writer, const NetVerbNames& names, const AuthoredValue& value,
                                     const DataFieldSchema& field)
{
    const AssetRef* asset = nullptr;
    GameplayTagId tag;
    EntityId entity;
    PersistentEntityId placed;
    if (value.TryGetAsset(asset))
        WriteAsset(writer, WireValue::Asset, *asset);
    else if (value.TryGetDataAsset(asset))
        WriteAsset(writer, WireValue::DataAsset, *asset);
    else if (value.TryGetTag(tag))
        return WriteTag(writer, names, tag);
    else if (value.TryGetEntity(entity))
        return WriteEntity(writer, names, entity, field);
    else if (value.TryGetPersistentEntity(placed))
    {
        WriteKind(writer, WireValue::PersistentEntity);
        writer.WriteU64(placed.Value);
    }
    else
        return NetVerbEncode::Unsendable;
    return NetVerbEncode::Ok;
}

NetVerbEncode WriteValue(NetWriter& writer, const NetVerbNames& names, const AuthoredValue& value,
                         const DataFieldSchema& field)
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
    else
        return WriteReferenceOrRefuse(writer, names, value, field);
    return NetVerbEncode::Ok;
}

bool ReadNumber(NetReader& reader, double& out)
{
    std::uint64_t bits = 0;
    if (!reader.ReadU64(bits))
        return false;
    out = std::bit_cast<double>(bits);
    return true;
}

NetVerbDecode ReadText(NetReader& reader, WireValue kind, AuthoredValue& out)
{
    std::string text;
    if (!reader.ReadString(text, kNetMaxVerbTextBytes))
        return NetVerbDecode::Malformed;
    out = kind == WireValue::Enum ? AuthoredValue::Enum(std::move(text)) : AuthoredValue::String(std::move(text));
    return NetVerbDecode::Ok;
}

NetVerbDecode ReadAsset(NetReader& reader, WireValue kind, AuthoredValue& out)
{
    AssetRef asset;
    std::uint16_t type = 0;
    if (!reader.ReadString(asset.Path, kNetMaxVerbTextBytes) || !reader.ReadU16(type)
        || (type != 0 && !AssetTypeFromNumber(type, asset.Type)))
        return NetVerbDecode::Malformed;
    out = kind == WireValue::DataAsset ? AuthoredValue::DataAsset(std::move(asset)) : AuthoredValue::Asset(std::move(asset));
    return NetVerbDecode::Ok;
}

NetVerbDecode ReadVector(NetReader& reader, AuthoredValue& out)
{
    AuthoredVectorValue vector;
    if (!reader.ReadU8(vector.Length) || vector.Length > vector.Components.size())
        return NetVerbDecode::Malformed;
    for (std::size_t i = 0; i < vector.Length; ++i)
        if (!ReadNumber(reader, vector.Components[i]))
            return NetVerbDecode::Malformed;
    out = AuthoredValue::Vector(vector);
    return NetVerbDecode::Ok;
}

NetVerbDecode ReadTag(NetReader& reader, const NetVerbNames& names, AuthoredValue& out)
{
    std::uint32_t key = 0;
    if (!reader.ReadU32(key))
        return NetVerbDecode::Malformed;
    const GameplayTagId tag = names.Tags != nullptr ? names.Tags->FindByWireKey(key) : GameplayTagId{};
    out = AuthoredValue::Tag(tag);
    return tag.IsValid() ? NetVerbDecode::Ok : NetVerbDecode::Unknown;
}

NetVerbDecode ReadEntity(NetReader& reader, const NetVerbNames& names, AuthoredValue& out)
{
    NetEntityId id;
    if (!reader.ReadU64(id.Value))
        return NetVerbDecode::Malformed;
    const EntityId entity = names.EntityOf ? names.EntityOf(id) : EntityId{};
    out = AuthoredValue::Entity(entity);
    return entity.IsValid() ? NetVerbDecode::Ok : NetVerbDecode::Unknown;
}

NetVerbDecode ReadPersistentEntity(NetReader& reader, AuthoredValue& out)
{
    PersistentEntityId placed;
    if (!reader.ReadU64(placed.Value) || !IsAuthoredPersistentEntityId(placed))
        return NetVerbDecode::Malformed;
    out = AuthoredValue::PersistentEntity(placed);
    return NetVerbDecode::Ok;
}

NetVerbDecode ReadScalar(NetReader& reader, WireValue kind, AuthoredValue& out)
{
    std::uint8_t flag = 0;
    std::uint64_t whole = 0;
    double number = 0.0;
    if (kind == WireValue::Bool)
    {
        if (!reader.ReadU8(flag) || flag > 1)
            return NetVerbDecode::Malformed;
        out = AuthoredValue::Bool(flag != 0);
    }
    else if (kind == WireValue::Int)
    {
        if (!reader.ReadU64(whole))
            return NetVerbDecode::Malformed;
        out = AuthoredValue::Int(static_cast<std::int64_t>(whole));
    }
    else
    {
        if (!ReadNumber(reader, number))
            return NetVerbDecode::Malformed;
        out = AuthoredValue::Float(number);
    }
    return NetVerbDecode::Ok;
}

NetVerbDecode ReadValue(NetReader& reader, const NetVerbNames& names, AuthoredValue& out)
{
    std::uint8_t raw = 0;
    if (!reader.ReadU8(raw))
        return NetVerbDecode::Malformed;
    const auto kind = static_cast<WireValue>(raw);
    switch (kind)
    {
    case WireValue::None: out = AuthoredValue{}; return NetVerbDecode::Ok;
    case WireValue::Bool:
    case WireValue::Int:
    case WireValue::Float: return ReadScalar(reader, kind, out);
    case WireValue::String:
    case WireValue::Enum: return ReadText(reader, kind, out);
    case WireValue::Vector: return ReadVector(reader, out);
    case WireValue::Asset:
    case WireValue::DataAsset: return ReadAsset(reader, kind, out);
    case WireValue::Tag: return ReadTag(reader, names, out);
    case WireValue::Entity: return ReadEntity(reader, names, out);
    case WireValue::PersistentEntity: return ReadPersistentEntity(reader, out);
    }
    return NetVerbDecode::Malformed;
}

// A persistent identity is checked as the entity the dispatcher turns it into.
bool FitsDeclaredField(const AuthoredValue& value, const DataFieldSchema& field)
{
    return AuthoredValueSatisfiesField(
        value.Kind() == AuthoredValueKind::PersistentEntity ? AuthoredValue::Entity(EntityId{}) : value, field);
}
} // namespace

NetVerbEncode NetEncodeCosmeticVerb(const VerbDefinition& verb, const AuthoredArguments& arguments,
                                    const GravityFrame& gravityFrame, const NetVerbNames& names, NetWriter& out)
{
    const std::vector<DataFieldSchema>& fields = verb.Arguments.Children;
    if (verb.Name.empty() || arguments.Size() > kNetMaxVerbArguments || arguments.Size() != fields.size())
        return NetVerbEncode::Unsendable;
    out.WriteString(verb.Name, kNetMaxVerbNameBytes);
    const GravityFrame told = GravityFrameToldToEffect(gravityFrame);
    const bool hasFrame = !TurnsNothing(told);
    out.WriteU8(static_cast<std::uint8_t>(arguments.Size() | (hasFrame ? kHasGravityFrame : 0u)));
    for (std::size_t slot = 0; slot < fields.size(); ++slot)
        if (const NetVerbEncode wrote = WriteValue(out, names, arguments.At(slot), fields[slot]);
            wrote != NetVerbEncode::Ok)
            return wrote;
    if (hasFrame && !NetWriteGravityFrame(out, told))
        return NetVerbEncode::Unsendable;
    return out.Overflowed() ? NetVerbEncode::Unsendable : NetVerbEncode::Ok;
}

NetVerbDecode NetDecodeCosmeticVerb(std::span<const std::byte> bytes, const NetVerbNames& names, NetCosmeticVerb& out)
{
    NetReader reader(bytes);
    std::uint8_t countAndFlag = 0;
    if (!reader.ReadString(out.Verb, kNetMaxVerbNameBytes) || out.Verb.empty() || !reader.ReadU8(countAndFlag))
        return NetVerbDecode::Malformed;
    const bool hasFrame = (countAndFlag & kHasGravityFrame) != 0;
    const std::size_t count = countAndFlag & kArgumentCountMask;
    if (count > kNetMaxVerbArguments)
        return NetVerbDecode::Malformed;
    out.Arguments.Resize(count);
    NetVerbDecode overall = NetVerbDecode::Ok;
    for (std::size_t slot = 0; slot < count; ++slot)
    {
        AuthoredValue value;
        const NetVerbDecode read = ReadValue(reader, names, value);
        if (read == NetVerbDecode::Malformed)
            return read;
        if (read == NetVerbDecode::Unknown)
            overall = read;
        out.Arguments.Set(slot, std::move(value));
    }
    const std::optional<GravityFrame> gravityFrame = hasFrame ? NetReadGravityFrame(reader) : GravityFrame{};
    if (!gravityFrame)
        return NetVerbDecode::Malformed;
    out.GravityFrame = *gravityFrame;
    return reader.AtEnd() ? overall : NetVerbDecode::Malformed;
}

bool NetDecodeCosmeticVerbBatch(std::span<const std::byte> payload, NetCosmeticVerbBatch& out)
{
    NetReader reader(payload);
    std::uint8_t kind = 0;
    if (!reader.ReadU8(kind) || static_cast<NetPayloadKind>(kind) != NetPayloadKind::CosmeticVerb
        || !reader.ReadU64(out.Tick))
        return false;
    out.Verbs.clear();
    while (!reader.AtEnd())
        if (!reader.ReadBytes(out.Verbs.emplace_back(), kNetMaxFragmentPayloadBytes))
            return false;
    return true;
}

VerbAdmission NetRunCosmeticVerb(const NetCosmeticVerb& verb, VerbDispatcher& dispatcher)
{
    const VerbRegistry& verbs = dispatcher.Registry();
    const VerbId id = verbs.Find(verb.Verb);
    const VerbDefinition* definition = verbs.IsLive(id) ? verbs.Get(id) : nullptr;
    if (definition == nullptr)
        return VerbAdmission::UnresolvedBinding;
    if (definition->Scope != AuthoredScope::Cosmetic)
        return VerbAdmission::ScopeMismatch;
    const std::vector<DataFieldSchema>& fields = definition->Arguments.Children;
    if (fields.size() != verb.Arguments.Size())
        return VerbAdmission::InvalidArguments;
    for (std::size_t slot = 0; slot < fields.size(); ++slot)
        if (!FitsDeclaredField(verb.Arguments.At(slot), fields[slot]))
            return VerbAdmission::InvalidArguments;
    CompiledVerbBinding binding;
    binding.Catalog = verbs.Catalog();
    binding.Verb = id;
    binding.Revision = verbs.Revision(id);
    binding.Constants = verb.Arguments;
    return dispatcher.Invoke(binding, {}, { .Scope = AuthoredScope::Cosmetic, .GravityFrame = &verb.GravityFrame }).Status;
}
