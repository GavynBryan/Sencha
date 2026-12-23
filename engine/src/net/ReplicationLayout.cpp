#include <net/ReplicationLayout.h>

#include <net/ReplicationCodec.h>
#include <net/ReplicationRuntime.h>
#include <world/serialization/NamedIdVocabulary.h>

#include <cassert>
#include <cmath>

namespace
{
    // Fold one value into a running FNV-1a hash. The table hash has to be
    // identical on two machines that never share a pointer, so everything mixed
    // in here is a value the schema states, never an address.
    void MixBytes(std::uint64_t& hash, const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
    }

    void MixU64(std::uint64_t& hash, std::uint64_t value)
    {
        MixBytes(hash, &value, sizeof(value));
    }

    void MixText(std::uint64_t& hash, std::string_view text)
    {
        MixBytes(hash, text.data(), text.size());
    }

    void MixField(std::uint64_t& hash, const ReplicatedField& field)
    {
        // The name goes in because a field list that agrees on every offset
        // but disagrees on which member is which is still a disagreement.
        MixText(hash, field.Name);
        MixU64(hash, field.Offset);
        MixU64(hash, field.Size);
        MixU64(hash, field.Count);
        MixU64(hash, static_cast<std::uint64_t>(field.Scalar));
        MixU64(hash, field.Quantization.Bits);
        MixBytes(hash, &field.Quantization.Min, sizeof(float));
        MixBytes(hash, &field.Quantization.Max, sizeof(float));
        MixU64(hash, field.OwnerOnly ? 1u : 0u);
        MixU64(hash, field.OwnerLocal ? 1u : 0u);
    }

    void MixDefault(std::uint64_t& hash, std::span<const ReplicatedField> fields, std::span<const std::byte> defaults)
    {
        // Run by run: the padding between them is nobody's value.
        for (const ReplicatedField& field : fields)
            MixBytes(hash, defaults.data() + field.Offset, field.Size * field.Count);
    }

    bool IsWireScalar(FieldScalar scalar)
    {
        switch (scalar)
        {
        case FieldScalar::Bool:
        case FieldScalar::Int32:
        case FieldScalar::UInt32:
        case FieldScalar::UInt64:
        case FieldScalar::Float:
        case FieldScalar::Double:
        case FieldScalar::Color3:
            return true;
        case FieldScalar::Unsupported:
            break;
        }
        return false;
    }

    // Whether the codec has a load and a store sized to this leaf. Integers are
    // the only category whose declared width is not implied by its name: bool,
    // float, and double each have exactly one, while every integral narrower
    // than four bytes is described as the 32-bit category and kept at its own
    // size.
    bool WidthIsAddressable(FieldScalar scalar, std::size_t size)
    {
        switch (scalar)
        {
        case FieldScalar::Bool:   return size == sizeof(bool);
        case FieldScalar::Int32:
        case FieldScalar::UInt32: return size == 1 || size == 2 || size == 4;
        // Full width only: what needs eight bytes is an identity, and half of
        // one is not a smaller identity.
        case FieldScalar::UInt64: return size == sizeof(std::uint64_t);
        case FieldScalar::Float:  return size == sizeof(float);
        case FieldScalar::Double: return size == sizeof(double);
        case FieldScalar::Color3:
        case FieldScalar::Unsupported:
            break;
        }
        return false;
    }

    bool QuantizationIsUsable(FieldScalar scalar, const FieldQuantization& q)
    {
        if (!q.IsQuantized())
            return true;
        // Only a float has a range to quantize into, and only the float paths
        // in the codec consult one. Refused here rather than ignored there:
        // the sizer reserves the declared bits for anything that carries a
        // range, so a range on an integer makes the planner and the writer
        // disagree about the same field -- and at the moment a snapshot is
        // filled to its budget, that disagreement is a peer that silently
        // receives nothing at all.
        if (scalar != FieldScalar::Float)
            return false;
        // 32 bits is the ceiling because the encoder works in a 32-bit integer
        // domain; a range that is empty or not finite has no fixed-point form.
        return q.Bits <= 32
            && std::isfinite(q.Min)
            && std::isfinite(q.Max)
            && q.Max > q.Min;
    }
}

std::string_view ReplicationLayoutErrorToString(ReplicationLayoutError error)
{
    switch (error)
    {
    case ReplicationLayoutError::None:                return "none";
    case ReplicationLayoutError::UnsupportedField:    return "unsupported field type";
    case ReplicationLayoutError::NoReplicatedFields:  return "no replicated fields";
    case ReplicationLayoutError::InvalidQuantization: return "invalid quantization range";
    case ReplicationLayoutError::TooManyFields:       return "too many replicated fields";
    case ReplicationLayoutError::ContradictoryFieldPolicy:
        return "owner-only and everyone-but-owner on one field";
    case ReplicationLayoutError::ListTooLarge:
        return "a list at its most would not fit one snapshot";
    case ReplicationLayoutError::NotFiniteDefault:
        return "a default that is not finite";
    }
    return "unknown";
}

void ReplicationLayout::Fail(ReplicationLayoutError error, std::string detail)
{
    // First failure wins: it is the one that explains the rest.
    if (Error_ != ReplicationLayoutError::None)
        return;
    Error_ = error;
    ErrorDetail_ = std::move(detail);
}

bool ReplicationLayout::CompileFields(std::string_view owner, std::size_t size,
                                      const std::vector<RuntimeField>& fields, std::vector<ReplicatedField>& out)
{
    for (const RuntimeField& field : fields)
    {
        // Checked first because it subsumes the rest: a field that never leaves
        // this machine cannot also be contradictory about who receives it, and
        // an inherited LocalOnly landing on a member that named an audience of
        // its own is a narrowing rather than a disagreement.
        if (field.LocalOnly)
            continue;

        if (field.OwnerOnly && field.OwnerLocal)
        {
            Fail(ReplicationLayoutError::ContradictoryFieldPolicy,
                 std::string(owner) + "." + field.Name);
            return false;
        }

        if (!IsWireScalar(field.Scalar))
        {
            Fail(ReplicationLayoutError::UnsupportedField,
                 std::string(owner) + "." + field.Name);
            return false;
        }

        // A Color3 leaf is three floats the flattener collapsed into one entry;
        // the wire treats it as the three floats it is. Resolved before
        // anything is validated, so every check below asks about the scalar the
        // codec will actually see rather than the one the schema wrote down.
        const bool packedColor = field.Scalar == FieldScalar::Color3;
        const FieldScalar wire = packedColor ? FieldScalar::Float : field.Scalar;
        const std::size_t wireSize = packedColor ? sizeof(float) : field.Size;

        if (!QuantizationIsUsable(wire, field.Quantization))
        {
            Fail(ReplicationLayoutError::InvalidQuantization,
                 std::string(owner) + "." + field.Name);
            return false;
        }

        ReplicatedField compiled;
        compiled.Name = field.Name;
        compiled.Offset = field.Offset;
        compiled.Count = packedColor ? std::uint8_t{ 3 } : field.Count;
        compiled.Size = wireSize;
        compiled.Scalar = wire;
        compiled.Quantization = field.Quantization;
        compiled.OwnerOnly = field.OwnerOnly;
        compiled.OwnerLocal = field.OwnerLocal;

        assert(compiled.Offset + compiled.Count * compiled.Size <= size
               && "a replicated field runs past the end of its component");
        // The width the codec will actually touch, which is not the same
        // question as the one above: that one asks whether the field fits its
        // component, this one asks whether the codec has an access sized to the
        // field. Every integral narrower than four bytes lands in the 32-bit
        // category, so the category cannot answer it.
        assert(WidthIsAddressable(compiled.Scalar, compiled.Size)
               && "a replicated field has a width the codec cannot address");
        (void)size;
        out.push_back(std::move(compiled));
    }
    return true;
}

bool ReplicationLayout::CompileListErased(std::string_view component, std::string_view name, std::size_t stride,
                                          std::uint16_t most, const std::vector<RuntimeField>& fields,
                                          std::span<const std::byte> elementDefault, std::vector<ReplicatedList>& out)
{
    const std::string qualified = std::string(component) + "." + std::string(name);
    ReplicatedList list;
    list.Name = std::string(name);
    list.Stride = stride;
    list.MaxCount = most;
    if (!CompileFields(qualified, stride, fields, list.Fields))
        return false;
    if (list.Fields.empty())
    {
        Fail(ReplicationLayoutError::NoReplicatedFields, qualified);
        return false;
    }
    if (list.Fields.size() > kMaxReplicatedRunsPerListElement)
    {
        Fail(ReplicationLayoutError::TooManyFields, qualified);
        return false;
    }
    if (!CompileDefault(qualified, list.Fields, elementDefault, list.ElementDefault))
        return false;
    out.push_back(std::move(list));
    return true;
}

bool ReplicationLayout::AddErased(ComponentTypeId type,
                                  std::string_view name,
                                  std::size_t size,
                                  bool predicted,
                                  const std::vector<RuntimeField>& fields,
                                  std::vector<ReplicatedList> lists)
{
    assert(!Sealed_ && "Cannot add components after ReplicationLayout::Seal");

    if (Find(type) != nullptr)
        return false;  // Idempotent, like the world schema's own Add.

    assert(Components_.size() < kMaxReplicatedComponents
           && "ReplicationLayout exceeds the one-byte component key budget");

    ReplicatedComponent component;
    component.Type = type;
    component.Name = name;
    component.Size = size;
    component.LocalSize = size;
    component.Predicted = predicted;
    component.Lists = std::move(lists);

    if (!CompileFields(name, size, fields, component.Fields))
        return false;

    if (component.Fields.empty() && component.Lists.empty())
    {
        Fail(ReplicationLayoutError::NoReplicatedFields, std::string(name));
        return false;
    }
    if (component.Fields.size() + component.Lists.size() > kMaxReplicatedFieldsPerComponent)
    {
        Fail(ReplicationLayoutError::TooManyFields, std::string(name));
        return false;
    }
    if (!component.Lists.empty() && (ReplicationMaxComponentBits(component) + 7) / 8 > kNetDefaultSnapshotBytes)
    {
        Fail(ReplicationLayoutError::ListTooLarge, std::string(name));
        return false;
    }

    Components_.push_back(std::move(component));
    return true;
}

bool ReplicationLayout::KeepWithDefault(std::span<const std::byte> head)
{
    ReplicatedComponent& added = Components_.back();
    if (CompileDefault(added.Name, added.Fields, head, added.WireDefault))
        return true;
    Components_.pop_back();
    return false;
}

bool ReplicationLayout::CompileDefault(std::string_view owner, std::span<const ReplicatedField> fields,
                                       std::span<const std::byte> declared, std::vector<std::byte>& out)
{
    out.assign(declared.begin(), declared.end());
    for (const ReplicatedField& field : fields)
    {
        if (ReplicationSnapRunsToWire(std::span(&field, 1), out))
            continue;
        Fail(ReplicationLayoutError::NotFiniteDefault, std::string(owner) + "." + field.Name);
        return false;
    }
    return true;
}

void ReplicationLayout::Seal()
{
    assert(!Sealed_ && "ReplicationLayout already sealed");
    Sealed_ = true;
}

const ReplicatedComponent* ReplicationLayout::Find(ComponentTypeId type) const
{
    for (const ReplicatedComponent& component : Components_)
    {
        if (component.Type == type)
            return &component;
    }
    return nullptr;
}

const ReplicatedComponent* ReplicationLayout::At(std::uint8_t index) const
{
    return index < Components_.size() ? &Components_[index] : nullptr;
}

std::uint64_t ReplicationLayout::TableHash() const
{
    std::uint64_t hash = 14695981039346656037ull;
    MixU64(hash, Components_.size());
    for (const ReplicatedComponent& component : Components_)
    {
        MixU64(hash, component.Type.Value);
        MixU64(hash, component.Size);
        // A peer that sends a component's bytes and one that sends its wire
        // image disagree even when the sizes happen to match. Mixed only for a
        // translated component, so a table without one keeps its hash.
        if (component.ToWire != nullptr)
            MixU64(hash, component.LocalSize);
        MixU64(hash, component.Fields.size());
        for (const ReplicatedField& field : component.Fields)
            MixField(hash, field);
        MixDefault(hash, component.Fields, component.WireDefault);
        if (component.Lists.empty())
            continue;
        MixU64(hash, component.Lists.size());
        for (const ReplicatedList& list : component.Lists)
        {
            MixText(hash, list.Name);
            MixU64(hash, list.Stride);
            MixU64(hash, list.MaxCount);
            MixU64(hash, list.Fields.size());
            for (const ReplicatedField& field : list.Fields)
                MixField(hash, field);
            MixDefault(hash, list.Fields, list.ElementDefault);
        }
    }
    return hash;
}

std::vector<ReplicatedNamedLeaf> ReplicatedNamedLeaves(const std::vector<RuntimeField>& fields)
{
    std::vector<ReplicatedNamedLeaf> leaves;
    for (const RuntimeField& field : fields)
        if (field.Names != nullptr && field.Names->WireKey != nullptr && !field.LocalOnly
            && field.Size == sizeof(std::uint32_t))
            leaves.push_back({ field.Offset, field.Names });
    return leaves;
}

void TranslateNamedLeaves(std::span<const ReplicatedNamedLeaf> leaves, const ReplicationWireContext& context,
                          std::span<std::byte> image, bool toWire)
{
    for (const ReplicatedNamedLeaf& leaf : leaves)
    {
        std::uint32_t value = 0;
        std::memcpy(&value, image.data() + leaf.Offset, sizeof(value));
        if (value != 0)
            value = context.Entities == nullptr ? 0u
                    : toWire                    ? leaf.Names->WireKey(*context.Entities, value)
                                                : leaf.Names->FromWireKey(*context.Entities, value);
        std::memcpy(image.data() + leaf.Offset, &value, sizeof(value));
    }
}
