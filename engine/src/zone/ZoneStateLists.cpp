#include <zone/ZoneStateLists.h>

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/serialization/BinaryReader.h>
#include <core/serialization/BinaryWriter.h>
#include <core/serialization/Serialize.h>
#include <math/MathSchemas.h>
#include <world/transform/TransformComponents.h>

#include <cstring>
#include <sstream>
#include <utility>

namespace
{
    constexpr std::uint32_t kMaxEntries = 1u << 24;
    constexpr std::uint32_t kMaxText = 1u << 26;

    std::vector<std::byte> BytesOf(const std::ostringstream& stream)
    {
        const std::string text = stream.str();
        std::vector<std::byte> bytes(text.size());
        std::memcpy(bytes.data(), text.data(), text.size());
        return bytes;
    }

    class SpanStream
    {
    public:
        explicit SpanStream(std::span<const std::byte> bytes)
            : Stream(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()), std::ios::binary)
            , Reader(Stream)
        {
        }

        BinaryReader& Read() { return Reader; }
        [[nodiscard]] bool AtEnd() { return Stream.peek() == std::istream::traits_type::eof(); }

    private:
        std::istringstream Stream;
        BinaryReader Reader;
    };

    bool WriteBytes(BinaryWriter& writer, std::span<const std::byte> bytes)
    {
        return writer.Write(static_cast<std::uint32_t>(bytes.size()))
            && (bytes.empty()
                || writer.WriteBytes(reinterpret_cast<const char*>(bytes.data()),
                                     static_cast<std::streamsize>(bytes.size())));
    }

    bool ReadBytes(BinaryReader& reader, std::vector<std::byte>& bytes)
    {
        std::uint32_t size = 0;
        if (!reader.Read(size) || size > kMaxText)
            return false;
        bytes.resize(size);
        return size == 0 || reader.ReadBytes(reinterpret_cast<char*>(bytes.data()), size);
    }
}

bool IsMadeGainedForm(std::string_view form)
{
    return form == kWholeGainedForm || form == kSourceGainedForm || form == kMovedGainedForm;
}

bool IsKnownZoneList(std::string_view name)
{
    return name == kDestroyedZoneList || name == kChangedZoneList || name == kHeldZoneList || name == kGainedZoneList
        || name == kOccupiedZoneList || name == kMovedZoneList || name == kHuntingZoneList;
}

EncodedZoneLists EncodeZoneLists(std::span<const ZoneStateList> lists)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(lists.size()));
    for (const ZoneStateList& list : lists)
        ok = ok && Serialize(writer, list.Name) && writer.Write(list.Version) && WriteBytes(writer, list.Payload);
    return ok ? std::make_shared<const std::vector<std::byte>>(BytesOf(stream)) : nullptr;
}

std::optional<std::vector<ZoneStateList>> DecodeZoneLists(std::span<const std::byte> bytes)
{
    SpanStream stream(bytes);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<ZoneStateList> lists(count);
    for (ZoneStateList& list : lists)
        if (!Deserialize(stream.Read(), list.Name, kMaxText) || !stream.Read().Read(list.Version)
            || !ReadBytes(stream.Read(), list.Payload))
            return std::nullopt;
    if (!stream.AtEnd())
        return std::nullopt;
    return lists;
}

std::vector<std::byte> EncodeOccupiedList(std::span<const SensorSeed> pairs)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(pairs.size()));
    for (const SensorSeed& pair : pairs)
        ok = ok && writer.Write(pair.Sensor.Value) && writer.Write(pair.Occupant.Value);
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<std::vector<SensorSeed>> DecodeOccupiedList(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<SensorSeed> pairs(count);
    for (SensorSeed& pair : pairs)
        if (!stream.Read().Read(pair.Sensor.Value) || !stream.Read().Read(pair.Occupant.Value))
            return std::nullopt;
    if (!stream.AtEnd())
        return std::nullopt;
    return pairs;
}

std::vector<std::byte> EncodeMovedList(std::span<const MovedZonePointer> pointers)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(pointers.size()));
    for (const MovedZonePointer& pointer : pointers)
        ok = ok && writer.Write(pointer.Id.Value) && writer.Write(pointer.Holder.Value);
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<std::vector<MovedZonePointer>> DecodeMovedList(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<MovedZonePointer> pointers(count);
    for (MovedZonePointer& pointer : pointers)
        if (!stream.Read().Read(pointer.Id.Value) || !stream.Read().Read(pointer.Holder.Value))
            return std::nullopt;
    if (!stream.AtEnd())
        return std::nullopt;
    return pointers;
}

std::vector<std::byte> EncodeHuntingList(std::span<const HuntingZoneEntry> entries)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(entries.size()));
    for (const HuntingZoneEntry& entry : entries)
        ok = ok && writer.Write(entry.Id.Value) && writer.Write(entry.Next.Value) && writer.Write(entry.SecondsLeft)
            && writer.Write(entry.Speed) && writer.Write(entry.Lift) && Serialize(writer, entry.Profile)
            && writer.Write(entry.Quarry.Value) && writer.Write(entry.Position.X) && writer.Write(entry.Position.Y)
            && writer.Write(entry.Position.Z) && writer.Write(static_cast<std::uint8_t>(entry.Replicated ? 1 : 0));
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<std::vector<HuntingZoneEntry>> DecodeHuntingList(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<HuntingZoneEntry> entries(count);
    for (HuntingZoneEntry& entry : entries)
    {
        std::uint8_t replicated = 0;
        if (!stream.Read().Read(entry.Id.Value) || !stream.Read().Read(entry.Next.Value)
            || !stream.Read().Read(entry.SecondsLeft) || !stream.Read().Read(entry.Speed)
            || !stream.Read().Read(entry.Lift) || !Deserialize(stream.Read(), entry.Profile, kMaxText)
            || !stream.Read().Read(entry.Quarry.Value) || !stream.Read().Read(entry.Position.X)
            || !stream.Read().Read(entry.Position.Y) || !stream.Read().Read(entry.Position.Z)
            || !stream.Read().Read(replicated) || replicated > 1)
            return std::nullopt;
        entry.Replicated = replicated == 1;
    }
    if (!stream.AtEnd())
        return std::nullopt;
    return entries;
}

std::vector<std::byte> EncodeIdList(std::span<const PersistentEntityId> ids)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(ids.size()));
    for (const PersistentEntityId id : ids)
        ok = ok && writer.Write(id.Value);
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<std::vector<PersistentEntityId>> DecodeIdList(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<PersistentEntityId> destroyed(count);
    for (PersistentEntityId& id : destroyed)
        if (!stream.Read().Read(id.Value))
            return std::nullopt;
    if (!stream.AtEnd())
        return std::nullopt;
    return destroyed;
}

std::vector<std::byte> EncodeEntityList(std::span<const ZoneListEntity> entities)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(entities.size()));
    for (const ZoneListEntity& entity : entities)
        ok = ok && writer.Write(entity.Id.Value) && Serialize(writer, JsonStringify(entity.Value));
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<std::vector<ZoneListEntity>> DecodeEntityList(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<ZoneListEntity> entities(count);
    std::string text;
    for (ZoneListEntity& entity : entities)
    {
        if (!stream.Read().Read(entity.Id.Value) || !Deserialize(stream.Read(), text, kMaxText))
            return std::nullopt;
        std::optional<JsonValue> value = JsonParse(text);
        if (!value.has_value() || !value->IsObject())
            return std::nullopt;
        entity.Value = std::move(*value);
    }
    if (!stream.AtEnd())
        return std::nullopt;
    return entities;
}

std::vector<std::byte> EncodeGainedList(std::span<const GainedZoneMember> members)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    bool ok = writer.Write(static_cast<std::uint32_t>(members.size()));
    for (const GainedZoneMember& member : members)
    {
        std::ostringstream inner(std::ios::binary);
        BinaryWriter body(inner);
        ok = ok && Serialize(body, member.Form) && WriteBytes(body, member.Payload)
            && WriteBytes(writer, BytesOf(inner));
    }
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<std::vector<GainedZoneMember>> DecodeGainedList(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    std::uint32_t count = 0;
    if (!stream.Read().Read(count) || count > kMaxEntries)
        return std::nullopt;
    std::vector<GainedZoneMember> members(count);
    std::vector<std::byte> framed;
    for (GainedZoneMember& member : members)
    {
        if (!ReadBytes(stream.Read(), framed))
            return std::nullopt;
        SpanStream body(framed);
        if (!Deserialize(body.Read(), member.Form, kMaxText) || !ReadBytes(body.Read(), member.Payload)
            || !body.AtEnd())
            return std::nullopt;
    }
    if (!stream.AtEnd())
        return std::nullopt;
    return members;
}

std::vector<std::byte> EncodeGainedMember(const ZoneListEntity& entity)
{
    std::ostringstream stream(std::ios::binary);
    BinaryWriter writer(stream);
    const bool ok = writer.Write(entity.Id.Value) && Serialize(writer, JsonStringify(entity.Value));
    return ok ? BytesOf(stream) : std::vector<std::byte>{};
}

std::optional<ZoneListEntity> DecodeGainedMember(std::span<const std::byte> payload)
{
    SpanStream stream(payload);
    ZoneListEntity entity;
    std::string text;
    if (!stream.Read().Read(entity.Id.Value) || !Deserialize(stream.Read(), text, kMaxText) || !stream.AtEnd())
        return std::nullopt;
    std::optional<JsonValue> value = JsonParse(text);
    if (!value.has_value() || !value->IsObject())
        return std::nullopt;
    entity.Value = std::move(*value);
    return entity;
}

std::optional<PersistentEntityId> GainedMemberId(std::span<const std::byte> payload)
{
    PersistentEntityId id;
    if (payload.size() < sizeof(id.Value))
        return std::nullopt;
    SpanStream stream(payload.first(sizeof(id.Value)));
    if (!stream.Read().Read(id.Value))
        return std::nullopt;
    return id;
}

namespace
{
    // The keys of the forms' JSON objects: docs/gameplay/saves.md, "What moved".
    constexpr std::string_view kSourceKey = "source";
    constexpr std::string_view kRootKey = "root";
    constexpr std::string_view kPatchKey = "patch";
    constexpr std::string_view kOriginKey = "origin";
    constexpr std::string_view kParentKey = "parent";
    constexpr std::string_view kPlaceKey = "place";
    constexpr std::string_view kRecordKey = "record";
    constexpr std::string_view kReplicatedKey = "replicated";
    constexpr std::string_view kNewKey = "new";
    constexpr std::string_view kAskedAtEntityKey = "asked_at_entity";

    std::optional<Transform3f> ReadTransform(const JsonValue* value)
    {
        Transform3f transform = Transform3f::Identity();
        return value != nullptr && FromJson(*value, transform) ? std::optional(transform) : std::nullopt;
    }

    // Written only when set. False when it is there and not a flag.
    bool ReadFlag(const JsonValue& saved, std::string_view key, bool& flag)
    {
        const JsonValue* value = saved.Find(key);
        if (value != nullptr && !value->IsBool())
            return false;
        flag = value != nullptr && value->AsBool();
        return true;
    }

    // Where a form keeps its place in its JSON object; null for a form with none.
    JsonValue* PlaceField(std::string_view form, JsonValue& value, std::string_view wholeTransformKey)
    {
        if (form == kMovedGainedForm)
            return value.Find(kPlaceKey);
        if (form == kSourceGainedForm)
            return value.Find(kRootKey);
        return form == kWholeGainedForm && !wholeTransformKey.empty() ? value.Find(wholeTransformKey) : nullptr;
    }
}

GainedZoneMember EncodeSourceGainedMember(const SourceGainedMember& member)
{
    JsonValue::Object value;
    value.emplace_back(kSourceKey, JsonValue(AssetIdToString(member.Source)));
    value.emplace_back(kRootKey, ToJson(member.Root));
    value.emplace_back(kPatchKey, member.Patch);
    if (member.New)
        value.emplace_back(kNewKey, JsonValue(true));
    if (member.AskedAtEntity.IsValid())
        value.emplace_back(kAskedAtEntityKey, JsonValue(PersistentEntityIdToString(member.AskedAtEntity)));
    if (member.Replicated)
        value.emplace_back(kReplicatedKey, JsonValue(true));
    return GainedZoneMember{ std::string(kSourceGainedForm),
                             EncodeGainedMember(ZoneListEntity{ member.Id, JsonValue(std::move(value)) }) };
}

std::optional<SourceGainedMember> DecodeSourceGainedMember(std::span<const std::byte> payload)
{
    std::optional<ZoneListEntity> saved = DecodeGainedMember(payload);
    if (!saved.has_value())
        return std::nullopt;
    const JsonValue* source = saved->Value.Find(kSourceKey);
    const std::optional<AssetId> asset =
        source != nullptr && source->IsString() ? AssetIdFromString(source->AsString()) : std::nullopt;
    const std::optional<Transform3f> root = ReadTransform(saved->Value.Find(kRootKey));
    JsonValue* patch = saved->Value.Find(kPatchKey);
    if (!asset.has_value() || !root.has_value() || patch == nullptr || !patch->IsObject())
        return std::nullopt;
    SourceGainedMember member{ .Id = saved->Id, .Source = *asset, .Root = *root, .Patch = std::move(*patch) };
    if (!ReadFlag(saved->Value, kNewKey, member.New) || !ReadFlag(saved->Value, kReplicatedKey, member.Replicated))
        return std::nullopt;
    if (const JsonValue* asked = saved->Value.Find(kAskedAtEntityKey))
    {
        const std::optional<PersistentEntityId> at =
            asked->IsString() ? PersistentEntityIdFromString(asked->AsString()) : std::nullopt;
        if (!at.has_value())
            return std::nullopt;
        member.AskedAtEntity = *at;
    }
    return member;
}

GainedZoneMember EncodeMovedGainedMember(const MovedGainedMember& member)
{
    JsonValue::Object value;
    if (member.Origin.has_value())
        value.emplace_back(kOriginKey, JsonValue(ZoneIdToString(*member.Origin)));
    if (member.Parent.has_value())
        value.emplace_back(kParentKey, JsonValue(PersistentEntityIdToString(*member.Parent)));
    value.emplace_back(kPlaceKey, ToJson(member.Place));
    value.emplace_back(kRecordKey, member.Record);
    if (member.Replicated)
        value.emplace_back(kReplicatedKey, JsonValue(true));
    return GainedZoneMember{ std::string(kMovedGainedForm),
                             EncodeGainedMember(ZoneListEntity{ member.Id, JsonValue(std::move(value)) }) };
}

std::optional<MovedGainedMember> DecodeMovedGainedMember(std::span<const std::byte> payload)
{
    std::optional<ZoneListEntity> saved = DecodeGainedMember(payload);
    if (!saved.has_value() || !saved->Id.IsValid())
        return std::nullopt;
    MovedGainedMember member;
    member.Id = saved->Id;
    if (const JsonValue* origin = saved->Value.Find(kOriginKey))
    {
        member.Origin = origin->IsString() ? ZoneIdFromString(origin->AsString()) : std::nullopt;
        if (!member.Origin.has_value() || !IsAuthoredPersistentEntityId(member.Id))
            return std::nullopt;
    }
    if (const JsonValue* parent = saved->Value.Find(kParentKey))
    {
        member.Parent = parent->IsString() ? PersistentEntityIdFromString(parent->AsString()) : std::nullopt;
        if (!member.Parent.has_value())
            return std::nullopt;
    }
    const std::optional<Transform3f> place = ReadTransform(saved->Value.Find(kPlaceKey));
    JsonValue* record = saved->Value.Find(kRecordKey);
    if (!place.has_value() || record == nullptr || !record->IsObject())
        return std::nullopt;
    if (!ReadFlag(saved->Value, kReplicatedKey, member.Replicated))
        return std::nullopt;
    member.Place = *place;
    member.Record = std::move(*record);
    return member;
}

std::optional<Transform3f> GainedMemberPlace(const GainedZoneMember& member, std::string_view wholeTransformKey)
{
    std::optional<ZoneListEntity> saved = DecodeGainedMember(member.Payload);
    const JsonValue* field = saved.has_value() ? PlaceField(member.Form, saved->Value, wholeTransformKey) : nullptr;
    if (field == nullptr)
        return std::nullopt;
    if (member.Form == kWholeGainedForm)
    {
        LocalTransform local;
        return FromJson(*field, local) ? std::optional(local.Value) : std::nullopt;
    }
    return ReadTransform(field);
}

std::optional<GainedZoneMember> WithGainedMemberPlace(const GainedZoneMember& member, const Transform3f& place,
                                                      std::string_view wholeTransformKey)
{
    std::optional<ZoneListEntity> saved = DecodeGainedMember(member.Payload);
    JsonValue* field = saved.has_value() ? PlaceField(member.Form, saved->Value, wholeTransformKey) : nullptr;
    if (field == nullptr)
        return std::nullopt;
    *field = member.Form == kWholeGainedForm ? ToJson(LocalTransform{ place }) : ToJson(place);
    return GainedZoneMember{ member.Form, EncodeGainedMember(*saved) };
}
