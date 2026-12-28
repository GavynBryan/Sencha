#include <world/scene/SmapFormat.h>

#include "SmapWire.h"

#include <core/assets/AssetManifest.h>
#include <world/build/EntityBuildPackage.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/StoredComponentSchema.h>

#include <bit>
#include <cassert>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace
{
// Diagnostics. The byte level these sit above is in SmapWire.h.

void SetError(SmapError* error, std::string message)
{
    if (error != nullptr)
        error->Message = std::move(message);
}

std::string HexId(std::uint64_t value)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i)
    {
        out[static_cast<std::size_t>(i)] = digits[value & 0xF];
        value >>= 4;
    }
    return out;
}

using namespace SmapWire;


// The persistent id an entity's own persistent_id component carries, when the
// component is present and well-formed. Used to keep the record's identity
// field and the component from ever disagreeing on disk.
[[nodiscard]] std::optional<PersistentEntityId>
ComponentPersistentId(const IComponentSerializer& serializer, const JsonValue& payload)
{
    if (serializer.JsonKey() != "persistent_id" || !payload.IsObject())
        return std::nullopt;
    const JsonValue* id = payload.Find("id");
    if (id == nullptr || !id->IsString())
        return std::nullopt;
    return PersistentEntityIdFromString(id->AsString());
}

struct SectionRange
{
    std::uint32_t Id = 0;
    std::uint64_t Offset = 0;
    std::uint64_t Size = 0;
};

// The container below the records: header validated, content hash verified,
// string table decoded, one bounds-checked reader per remaining section.
struct ParsedContainer
{
    std::uint64_t ContentHash = 0;
    std::vector<std::string> Strings;
    ByteReader Dependencies{ {} };
    ByteReader Schemas{ {} };
    ByteReader Entities{ {} };
    ByteReader Sidecars{ {} };
    std::optional<ByteReader> Presentation;
};

// The magic, the version and the content hash itself; the hash covers every byte after them.
constexpr std::size_t kHashedFrom = 16;

[[nodiscard]] std::uint64_t HashAfterHeader(std::span<const std::byte> file)
{
    Fnv1a hash;
    hash.Bytes(file.subspan(kHashedFrom));
    return hash.Value();
}

[[nodiscard]] bool ParseContainer(std::span<const std::byte> bytes,
                                  ParsedContainer& out,
                                  SmapError* error)
{
    ByteReader header(bytes);
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    std::uint32_t sectionCount = 0;
    if (!header.U32(magic) || magic != kSmapMagic)
    {
        SetError(error, "Not a .smap file: bad magic.");
        return false;
    }
    if (!header.U32(version) || version != kSmapVersion)
    {
        SetError(error, "Unsupported .smap version " + std::to_string(version)
                            + " (this build reads version "
                            + std::to_string(kSmapVersion)
                            + "); recook the level.");
        return false;
    }
    if (!header.U64(out.ContentHash) || !header.U32(sectionCount)
        || sectionCount > 64)
    {
        SetError(error, "Truncated or malformed .smap header.");
        return false;
    }

    std::vector<SectionRange> directory;
    directory.reserve(sectionCount);
    for (std::uint32_t i = 0; i < sectionCount; ++i)
    {
        SectionRange range;
        if (!header.U32(range.Id) || !header.U64(range.Offset)
            || !header.U64(range.Size) || range.Offset > bytes.size()
            || range.Size > bytes.size() - range.Offset)
        {
            SetError(error, "Truncated or malformed .smap section directory.");
            return false;
        }
        directory.push_back(range);
    }

    // Past this point malformed data means a writer bug, not a damaged file.
    if (HashAfterHeader(bytes) != out.ContentHash)
    {
        SetError(error, ".smap content hash mismatch: the file is corrupt or "
                        "was truncated after cooking.");
        return false;
    }

    const auto section = [&](std::uint32_t id) -> std::optional<ByteReader> {
        for (const SectionRange& range : directory)
            if (range.Id == id)
                return ByteReader(
                    bytes.subspan(static_cast<std::size_t>(range.Offset),
                                  static_cast<std::size_t>(range.Size)));
        return std::nullopt;
    };

    ByteReader table{ {} };
    const std::pair<std::uint32_t, ByteReader*> required[] = {
        { kSmapSectionStrings, &table },
        { kSmapSectionDependencies, &out.Dependencies },
        { kSmapSectionSchemas, &out.Schemas },
        { kSmapSectionEntities, &out.Entities },
        { kSmapSectionSidecars, &out.Sidecars },
    };
    for (const auto& [id, reader] : required)
    {
        const std::optional<ByteReader> found = section(id);
        if (!found)
        {
            SetError(error, ".smap is missing a required section.");
            return false;
        }
        *reader = *found;
    }
    out.Presentation = section(kSmapSectionPresentation);

    std::uint64_t count = 0;
    if (!table.Varint(count) || !table.CanHold(count, 1))
    {
        SetError(error, "Malformed .smap string table.");
        return false;
    }
    out.Strings.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i)
    {
        std::uint64_t length = 0;
        std::string text;
        if (!table.Varint(length)
            || !table.Text(static_cast<std::size_t>(length), text))
        {
            SetError(error, "Malformed .smap string table.");
            return false;
        }
        out.Strings.push_back(std::move(text));
    }
    if (!table.AtEnd())
    {
        SetError(error, ".smap string table has trailing bytes.");
        return false;
    }
    return true;
}

[[nodiscard]] bool ParseDependencies(ParsedContainer& container,
                                     SmapContents& contents,
                                     SmapError* error)
{
    ByteReader& reader = container.Dependencies;
    std::uint64_t count = 0;
    // id + at least one path-index byte
    if (!reader.Varint(count) || !reader.CanHold(count, 9))
    {
        SetError(error, "Malformed .smap dependency table.");
        return false;
    }
    contents.Dependencies.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i)
    {
        std::uint64_t id = 0;
        std::uint64_t pathIndex = 0;
        if (!reader.U64(id) || !reader.Varint(pathIndex)
            || pathIndex >= container.Strings.size())
        {
            SetError(error, "Malformed .smap dependency table.");
            return false;
        }
        contents.Dependencies.push_back(SmapDependency{
            AssetId{ id },
            container.Strings[static_cast<std::size_t>(pathIndex)] });
    }
    if (!reader.AtEnd())
    {
        SetError(error, ".smap dependency table has trailing bytes.");
        return false;
    }
    return true;
}

[[nodiscard]] bool ReadInterned(ByteReader& reader, const std::vector<std::string>& strings, std::string& out)
{
    std::uint64_t index = 0;
    if (!reader.Varint(index) || index >= strings.size())
        return false;
    out = strings[static_cast<std::size_t>(index)];
    return true;
}

[[nodiscard]] bool ReadStoredField(ByteReader& reader, const std::vector<std::string>& strings, StoredField& field)
{
    std::uint8_t kind = 0;
    std::uint8_t arity = 0;
    std::string asset;
    if (!ReadInterned(reader, strings, field.Name) || !reader.U8(kind)
        || kind > static_cast<std::uint8_t>(StoredFieldKind::Opaque) || !ReadInterned(reader, strings, asset)
        || !reader.U8(arity) || arity > static_cast<std::uint8_t>(AssetArity::List) || !reader.U8(field.Count))
        return false;
    field.Kind = static_cast<StoredFieldKind>(kind);
    field.Arity = static_cast<AssetArity>(arity);
    return AssetTypeFromString(asset, field.Asset) || field.Kind != StoredFieldKind::Asset;
}

[[nodiscard]] bool ReadStoredSchema(ByteReader& reader, const std::vector<std::string>& strings,
                                    StoredComponentSchema& schema)
{
    std::uint64_t type = 0;
    std::uint64_t fieldCount = 0;
    if (!reader.U64(type) || !ReadInterned(reader, strings, schema.Key) || !reader.Varint(fieldCount)
        || !reader.CanHold(fieldCount, 5))
        return false;
    schema.Type = ComponentTypeId{ type };
    schema.Fields.resize(static_cast<std::size_t>(fieldCount));
    for (StoredField& field : schema.Fields)
        if (!ReadStoredField(reader, strings, field))
            return false;
    return true;
}

// Whether values stored as `stored` can be read by `serializer`. A field added
// since the cook has no value to read, and one removed has a value nothing reads; neither is a refusal.
[[nodiscard]] bool AcceptStoredSchema(const StoredComponentSchema& stored, const IComponentSerializer& serializer,
                                      std::vector<std::string>& warnings, SmapError* error)
{
    for (const StoredFieldChange& change : CompareStoredFields(stored, DescribeStoredComponent(serializer)))
    {
        const std::string field = "'" + stored.Key + "." + change.Field + "'";
        switch (change.Difference)
        {
        case StoredFieldDifference::Changed:
            SetError(error, "Component field " + field + " is stored another way in this build than when the scene was "
                            "cooked; recook the level.");
            return false;
        case StoredFieldDifference::Added:
            warnings.push_back("cooked before " + field + " existed and has no value for it; recook the level");
            break;
        case StoredFieldDifference::Removed:
            warnings.push_back("cooked with " + field + ", which this build does not have; recook the level");
            break;
        }
    }
    return true;
}

// The serializer for each component the entity records name by index.
[[nodiscard]] bool BindSchemas(ParsedContainer& container, const ComponentSerializerRegistry& serializers,
                               std::vector<const IComponentSerializer*>& bound, std::vector<std::string>& warnings,
                               SmapError* error)
{
    ByteReader& reader = container.Schemas;
    std::uint64_t count = 0;
    // type id + key + field count
    if (!reader.Varint(count) || !reader.CanHold(count, 10))
    {
        SetError(error, "Malformed .smap component schemas.");
        return false;
    }
    for (std::uint64_t i = 0; i < count; ++i)
    {
        StoredComponentSchema stored;
        if (!ReadStoredSchema(reader, container.Strings, stored))
        {
            SetError(error, "Malformed .smap component schemas.");
            return false;
        }
        const IComponentSerializer* serializer = serializers.FindByType(stored.Type);
        if (serializer == nullptr)
        {
            SetError(error, "The scene holds component '" + stored.Key + "' (" + HexId(stored.Type.Value)
                                + "), which this build does not register.");
            return false;
        }
        if (!AcceptStoredSchema(stored, *serializer, warnings, error))
            return false;
        bound.push_back(serializer);
    }
    if (!reader.AtEnd())
    {
        SetError(error, ".smap component schemas have trailing bytes.");
        return false;
    }
    return true;
}

[[nodiscard]] bool ReadSidecarRef(ByteReader& reader, const std::vector<std::string>& strings, AssetType type,
                                  AssetRef& ref)
{
    std::uint64_t id = 0;
    if (!reader.U64(id) || !ReadInterned(reader, strings, ref.Path))
        return false;
    ref.Id = AssetId{ id };
    ref.Type = type;
    return ref.IsValid();
}

[[nodiscard]] bool ReadCollision(ByteReader& reader, const std::vector<std::string>& strings, SmapCollision& collision)
{
    std::uint64_t surfaceCount = 0;
    if (!ReadSidecarRef(reader, strings, AssetType::Collision, collision.Shape) || !reader.F32(collision.Origin.X)
        || !reader.F32(collision.Origin.Y) || !reader.F32(collision.Origin.Z) || !reader.Varint(surfaceCount)
        || !reader.CanHold(surfaceCount, 1))
        return false;
    collision.Surfaces.resize(static_cast<std::size_t>(surfaceCount));
    for (std::string& surface : collision.Surfaces)
        if (!ReadInterned(reader, strings, surface))
            return false;
    return true;
}

// One sidecar: whether the scene has it, then `read` for what it is.
template <typename T, typename ReadValue>
[[nodiscard]] bool ReadNamedSidecar(ByteReader& reader, std::optional<T>& out, ReadValue&& read)
{
    std::uint8_t named = 0;
    if (!reader.U8(named) || named > 1)
        return false;
    return named == 0 || read(out.emplace());
}

[[nodiscard]] bool ParseSidecars(ParsedContainer& container, SmapSidecars& sidecars, SmapError* error)
{
    ByteReader& reader = container.Sidecars;
    const std::vector<std::string>& strings = container.Strings;
    const bool read =
        ReadNamedSidecar(reader, sidecars.Collision,
                         [&](SmapCollision& collision) { return ReadCollision(reader, strings, collision); })
        && ReadNamedSidecar(reader, sidecars.Probes,
                            [&](AssetRef& ref) { return ReadSidecarRef(reader, strings, AssetType::ProbeVolume, ref); })
        && ReadNamedSidecar(reader, sidecars.Navigation,
                            [&](AssetRef& ref) { return ReadSidecarRef(reader, strings, AssetType::Navigation, ref); })
        && ReadNamedSidecar(reader, sidecars.Acoustics,
                            [&](AssetRef& ref) { return ReadSidecarRef(reader, strings, AssetType::Acoustics, ref); })
        && reader.AtEnd();
    if (!read)
        SetError(error, "Malformed .smap sidecar section.");
    return read;
}

[[nodiscard]] bool ParsePresentation(ParsedContainer& container,
                                     SmapContents& contents,
                                     SmapError* error)
{
    if (!container.Presentation)
        return true;
    ByteReader& reader = *container.Presentation;
    std::uint32_t version = 0;
    if (!reader.U32(version))
    {
        SetError(error, "Malformed .smap presentation section.");
        return false;
    }
    if (version != kPresentationSettingsVersion)
    {
        SetError(error, "Presentation settings were cooked at version " + std::to_string(version)
                            + " but this build reads version " + std::to_string(kPresentationSettingsVersion)
                            + "; recook the level.");
        return false;
    }
    JsonValue value;
    std::string invalid;
    if (!DecodeValue(reader, container.Strings, value, 0) || !reader.AtEnd()
        || !ReadDataType(value, contents.Presentation, invalid, nullptr, "$"))
    {
        SetError(error, "Malformed .smap presentation section." + (invalid.empty() ? "" : " " + invalid));
        return false;
    }
    return true;
}

} // namespace

std::uint64_t ComponentSchemaFingerprint(const IComponentSerializer& serializer)
{
    const StoredComponentSchema schema = DescribeStoredComponent(serializer);
    Fnv1a hash;
    hash.Text(schema.Key);
    for (const StoredField& field : schema.Fields)
    {
        hash.Text(field.Name);
        hash.Byte(static_cast<std::uint8_t>(field.Kind));
        hash.Text(AssetTypeToString(field.Asset));
        hash.Byte(static_cast<std::uint8_t>(field.Arity));
        hash.Byte(field.Count);
    }
    return hash.Value();
}

namespace
{
    // The components the entity records have named so far, in the order they were first met.
    class SchemaTableBuilder
    {
    public:
        std::uint64_t IndexOf(const IComponentSerializer& serializer)
        {
            const auto [it, added] = Indices.try_emplace(&serializer, Schemas.size());
            if (added)
                Schemas.push_back(DescribeStoredComponent(serializer));
            return it->second;
        }

        void Encode(StringTableBuilder& strings, ByteBuilder& out) const
        {
            out.Varint(Schemas.size());
            for (const StoredComponentSchema& schema : Schemas)
            {
                out.U64(schema.Type.Value);
                out.Varint(strings.Intern(schema.Key));
                out.Varint(schema.Fields.size());
                for (const StoredField& field : schema.Fields)
                {
                    out.Varint(strings.Intern(field.Name));
                    out.U8(static_cast<std::uint8_t>(field.Kind));
                    out.Varint(strings.Intern(std::string(AssetTypeToString(field.Asset))));
                    out.U8(static_cast<std::uint8_t>(field.Arity));
                    out.U8(field.Count);
                }
            }
        }

    private:
        std::unordered_map<const IComponentSerializer*, std::uint64_t> Indices;
        std::vector<StoredComponentSchema> Schemas;
    };

    void EncodeSidecarRef(const AssetRef& ref, StringTableBuilder& strings, ByteBuilder& out)
    {
        out.U64(ref.Id.Value);
        out.Varint(strings.Intern(ref.Path));
    }

    void EncodeSidecars(const SmapSidecars& sidecars, StringTableBuilder& strings, ByteBuilder& out)
    {
        out.U8(sidecars.Collision.has_value());
        if (sidecars.Collision.has_value())
        {
            EncodeSidecarRef(sidecars.Collision->Shape, strings, out);
            out.F32(sidecars.Collision->Origin.X);
            out.F32(sidecars.Collision->Origin.Y);
            out.F32(sidecars.Collision->Origin.Z);
            out.Varint(sidecars.Collision->Surfaces.size());
            for (const std::string& surface : sidecars.Collision->Surfaces)
                out.Varint(strings.Intern(surface));
        }
        for (const std::optional<AssetRef>* ref : { &sidecars.Probes, &sidecars.Navigation, &sidecars.Acoustics })
        {
            out.U8(ref->has_value());
            if (ref->has_value())
                EncodeSidecarRef(**ref, strings, out);
        }
    }

    // A reference of the wrong kind or to nothing would only be found when the scene is loaded.
    [[nodiscard]] bool SidecarsNameTheirKind(const SmapSidecars& sidecars, SmapError* error)
    {
        const auto names = [](const AssetRef& ref, AssetType type) { return ref.Type == type && ref.IsValid(); };
        if ((!sidecars.Collision || names(sidecars.Collision->Shape, AssetType::Collision))
            && (!sidecars.Probes || names(*sidecars.Probes, AssetType::ProbeVolume))
            && (!sidecars.Navigation || names(*sidecars.Navigation, AssetType::Navigation))
            && (!sidecars.Acoustics || names(*sidecars.Acoustics, AssetType::Acoustics)))
            return true;
        SetError(error, "A scene's collision, probe, navigation or acoustic reference names no asset of that kind.");
        return false;
    }
}


bool WriteSmap(const SmapContents& contents,
               const ComponentSerializerRegistry& serializers,
               std::vector<std::byte>& out,
               SmapError* error)
{
    // Validate structure before emitting a byte: parent ordinals in range and
    // acyclic, every component known to this build, identity coherent. Ranges
    // first, so the cycle walks below never step through an unchecked ordinal.
    const std::size_t entityCount = contents.Entities.size();
    for (std::size_t i = 0; i < entityCount; ++i)
    {
        const std::uint32_t parent = contents.Entities[i].Parent;
        if (parent != UINT32_MAX && parent >= entityCount)
        {
            SetError(error, "Scene entity " + std::to_string(i)
                                + " parents to ordinal " + std::to_string(parent)
                                + ", past the last entity.");
            return false;
        }
    }
    for (std::size_t i = 0; i < entityCount; ++i)
    {
        // Walk the parent chain; a walk longer than the entity count has
        // revisited someone.
        std::uint32_t cursor = contents.Entities[i].Parent;
        for (std::size_t steps = 0; cursor != UINT32_MAX; ++steps)
        {
            if (cursor == i || steps > entityCount)
            {
                SetError(error, "Scene entity " + std::to_string(i)
                                    + " is part of a parent cycle.");
                return false;
            }
            cursor = contents.Entities[cursor].Parent;
        }
    }
    for (std::size_t i = 0; i < entityCount; ++i)
    {
        const SmapEntityRecord& record = contents.Entities[i];
        std::optional<PersistentEntityId> componentId;
        for (const auto& [type, payload] : record.Components)
        {
            const IComponentSerializer* serializer = serializers.FindByType(type);
            if (serializer == nullptr)
            {
                SetError(error, "Scene entity " + std::to_string(i)
                                    + " carries component id "
                                    + HexId(type.Value)
                                    + " with no registered serializer; it "
                                      "cannot be cooked by this build.");
                return false;
            }
            if (const auto id = ComponentPersistentId(*serializer, payload))
                componentId = id;
        }

        const PersistentEntityId recorded = record.Persistent;
        const PersistentEntityId carried = componentId.value_or(PersistentEntityId{});
        if (recorded != carried)
        {
            SetError(error, "Scene entity " + std::to_string(i)
                                + "'s recorded persistent id "
                                + HexId(recorded.Value)
                                + " disagrees with its persistent_id component ("
                                + HexId(carried.Value) + ").");
            return false;
        }
    }

    if (!SidecarsNameTheirKind(contents.Sidecars, error))
        return false;

    // Encode the value-bearing sections against a shared table. The table is
    // populated by this traversal, so STRS is serialized last but stored
    // first.
    StringTableBuilder strings;

    ByteBuilder deps;
    deps.Varint(contents.Dependencies.size());
    for (const SmapDependency& dependency : contents.Dependencies)
    {
        deps.U64(dependency.Id.Value);
        deps.Varint(strings.Intern(dependency.Path));
    }

    ByteBuilder entities;
    entities.Varint(entityCount);
    SchemaTableBuilder schemaTable;
    for (const SmapEntityRecord& record : contents.Entities)
    {
        entities.U64(record.Persistent.Value);
        entities.U32(record.Parent);
        entities.Varint(record.Components.size());
        for (const auto& [type, payload] : record.Components)
        {
            entities.Varint(schemaTable.IndexOf(*serializers.FindByType(type)));
            EncodeValue(payload, strings, entities);
        }
    }

    ByteBuilder schemas;
    schemaTable.Encode(strings, schemas);

    ByteBuilder sidecars;
    EncodeSidecars(contents.Sidecars, strings, sidecars);

    ByteBuilder presentation;
    if (!contents.Presentation.IsEmpty())
    {
        presentation.U32(kPresentationSettingsVersion);
        EncodeValue(WritePresentationSettingsLayer(contents.Presentation), strings, presentation);
    }

    ByteBuilder table;
    table.Varint(strings.Strings().size());
    for (const std::string& text : strings.Strings())
    {
        table.Varint(text.size());
        table.Raw(text);
    }

    // Assemble: header, directory, then the sections in fixed order.
    std::vector<std::pair<std::uint32_t, const ByteBuilder*>> sections = {
        { kSmapSectionStrings, &table },
        { kSmapSectionDependencies, &deps },
        { kSmapSectionSchemas, &schemas },
        { kSmapSectionEntities, &entities },
        { kSmapSectionSidecars, &sidecars },
    };
    if (!contents.Presentation.IsEmpty())
        sections.emplace_back(kSmapSectionPresentation, &presentation);

    ByteBuilder file;
    file.U32(kSmapMagic);
    file.U32(kSmapVersion);
    const std::size_t hashOffset = file.Size();
    file.U64(0); // content hash, patched below
    file.U32(static_cast<std::uint32_t>(sections.size()));

    std::uint64_t offset =
        file.Size() + sections.size() * (4 + 8 + 8); // past the directory
    for (const auto& [id, payload] : sections)
    {
        file.U32(id);
        file.U64(offset);
        file.U64(payload->Size());
        offset += payload->Size();
    }
    for (const auto& [id, payload] : sections)
        file.Append(*payload);

    file.PatchU64(hashOffset, HashAfterHeader(file.View()));
    out = file.Take();
    if (error != nullptr)
        error->Message.clear();
    return true;
}

bool ReadSmap(std::span<const std::byte> bytes,
              const ComponentSerializerRegistry& serializers,
              SmapContents& out,
              SmapError* error)
{
    ParsedContainer container;
    if (!ParseContainer(bytes, container, error))
        return false;

    SmapContents contents;
    contents.ContentHash = container.ContentHash;
    std::vector<const IComponentSerializer*> components;
    if (!ParseDependencies(container, contents, error)
        || !BindSchemas(container, serializers, components, contents.SchemaWarnings, error))
        return false;

    ByteReader& entityReader = container.Entities;
    std::uint64_t entityCount = 0;
    // persistent id + parent + at least one component-count byte
    if (!entityReader.Varint(entityCount) || !entityReader.CanHold(entityCount, 13))
    {
        SetError(error, "Malformed .smap entity section.");
        return false;
    }
    contents.Entities.reserve(static_cast<std::size_t>(entityCount));
    for (std::uint64_t i = 0; i < entityCount; ++i)
    {
        SmapEntityRecord record;
        std::uint64_t persistent = 0;
        std::uint64_t componentCount = 0;
        if (!entityReader.U64(persistent) || !entityReader.U32(record.Parent)
            || !entityReader.Varint(componentCount)
            // component index + at least one payload byte
            || !entityReader.CanHold(componentCount, 2))
        {
            SetError(error, "Malformed .smap entity record.");
            return false;
        }
        record.Persistent = PersistentEntityId{ persistent };
        if (record.Parent != UINT32_MAX && record.Parent >= entityCount)
        {
            SetError(error, ".smap entity " + std::to_string(i)
                                + " parents to an unknown entity.");
            return false;
        }

        record.Components.reserve(static_cast<std::size_t>(componentCount));
        for (std::uint64_t c = 0; c < componentCount; ++c)
        {
            std::uint64_t component = 0;
            if (!entityReader.Varint(component) || component >= components.size())
            {
                SetError(error, "Malformed .smap component record.");
                return false;
            }
            const IComponentSerializer& serializer = *components[static_cast<std::size_t>(component)];

            JsonValue payload;
            if (!DecodeValue(entityReader, container.Strings, payload, 0))
            {
                SetError(error, "Malformed payload for component '"
                                    + std::string(serializer.JsonKey())
                                    + "' in .smap.");
                return false;
            }
            record.Components.emplace_back(serializer.TypeId(), std::move(payload));
        }
        contents.Entities.push_back(std::move(record));
    }
    if (!entityReader.AtEnd())
    {
        SetError(error, ".smap entity section has trailing bytes.");
        return false;
    }

    if (!ParseSidecars(container, contents.Sidecars, error)
        || !ParsePresentation(container, contents, error))
        return false;

    out = std::move(contents);
    if (error != nullptr)
        error->Message.clear();
    return true;
}

bool ReadSmapMetadata(std::span<const std::byte> bytes,
                      SmapContents& out,
                      SmapError* error)
{
    ParsedContainer container;
    if (!ParseContainer(bytes, container, error))
        return false;

    SmapContents contents;
    contents.ContentHash = container.ContentHash;
    if (!ParseDependencies(container, contents, error)
        || !ParseSidecars(container, contents.Sidecars, error))
        return false;

    out = std::move(contents);
    if (error != nullptr)
        error->Message.clear();
    return true;
}

bool BuildEntityPackageFromSmap(const SmapContents& contents,
                                const ComponentSerializerRegistry& serializers,
                                EntityBuildPackage& package,
                                SmapError* error)
{
    return BuildEntityPackageFromSmap(contents, serializers, package,
                                      SmapPackageOptions{}, error);
}

bool BuildEntityPackageFromSmap(const SmapContents& contents,
                                const ComponentSerializerRegistry& serializers,
                                EntityBuildPackage& package,
                                const SmapPackageOptions& options,
                                SmapError* error)
{
    EntityBuildPackage built;
    std::vector<PackageEntityId> entities;
    entities.reserve(contents.Entities.size());

    for (std::size_t i = 0; i < contents.Entities.size(); ++i)
    {
        const SmapEntityRecord& record = contents.Entities[i];
        const PackageEntityId entity = built.CreateEntity();
        entities.push_back(entity);

        for (const auto& [type, payload] : record.Components)
        {
            const IComponentSerializer* serializer = serializers.FindByType(type);
            if (serializer == nullptr)
            {
                SetError(error, ".smap entity " + std::to_string(i)
                                    + " carries unregistered component id "
                                    + HexId(type.Value) + ".");
                return false;
            }
            if (options.StripAuthoredIdentity
                && serializer->Persistence() == ComponentPersistence::Identity)
                continue;
            if (!built.AddSerializedJson(entity, type, payload))
            {
                SetError(error, ".smap entity " + std::to_string(i)
                                    + " carries component '"
                                    + std::string(serializer->JsonKey())
                                    + "' twice.");
                return false;
            }
        }

        if (!options.StripAuthoredIdentity && record.Persistent.IsValid())
            (void)built.SetPersistentId(entity, record.Persistent);
        else if (record.Persistent.IsValid())
            (void)built.SetMemberId(entity, record.Persistent);
    }

    for (std::size_t i = 0; i < contents.Entities.size(); ++i)
    {
        const std::uint32_t parent = contents.Entities[i].Parent;
        if (parent == UINT32_MAX)
            continue;
        if (parent >= entities.size()
            || !built.SetParent(entities[i], entities[parent]))
        {
            SetError(error, ".smap entity " + std::to_string(i)
                                + " has an invalid parent relation.");
            return false;
        }
    }

    package = std::move(built);
    if (error != nullptr)
        error->Message.clear();
    return true;
}

std::size_t CountRootRecords(const SmapContents& contents)
{
    std::size_t roots = 0;
    for (const SmapEntityRecord& entity : contents.Entities)
        if (entity.Parent == UINT32_MAX)
            ++roots;
    return roots;
}

std::vector<AssetRef> AssetsNamedBy(const SmapContents& scene)
{
    std::vector<AssetRef> named;
    const SmapSidecars& sidecars = scene.Sidecars;
    if (sidecars.Collision)
        named.push_back(sidecars.Collision->Shape);
    for (const std::optional<AssetRef>& sidecar : { sidecars.Probes, sidecars.Navigation, sidecars.Acoustics })
        if (sidecar)
            named.push_back(*sidecar);
    for (const SmapDependency& dependency : scene.Dependencies)
        named.push_back({ .Path = dependency.Path, .Id = dependency.Id });
    return named;
}

std::vector<std::string> ResolveSmapDependencyPaths(
    std::span<const SmapDependency> dependencies, const AssetRegistry& registry)
{
    AssetManifest manifest;
    manifest.Entries.reserve(dependencies.size());
    for (const SmapDependency& dependency : dependencies)
        manifest.Entries.push_back(
            AssetManifestEntry{ dependency.Id, dependency.Path });
    return ResolveManifestPaths(manifest, registry);
}
