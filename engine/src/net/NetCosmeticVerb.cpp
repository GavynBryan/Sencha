#include <net/NetCosmeticVerb.h>

#include <authored/VerbDispatcher.h>
#include <net/NetChannel.h>

#include <utility>

namespace
{
// A persistent identity is checked as the entity the dispatcher turns it into.
bool FitsDeclaredField(const AuthoredValue& value, const DataFieldSchema& field)
{
    return AuthoredValueSatisfiesField(
        value.Kind() == AuthoredValueKind::PersistentEntity ? AuthoredValue::Entity(EntityId{}) : value, field);
}
} // namespace

NetEncodeResult NetEncodeCosmeticVerb(const VerbDefinition& verb, const AuthoredArguments& arguments,
                                    const NetWireNames& names, NetWriter& out)
{
    const std::vector<DataFieldSchema>& fields = verb.Arguments.Children;
    if (verb.Name.empty() || arguments.Size() > kNetMaxVerbArguments || arguments.Size() != fields.size())
        return NetEncodeResult::Unsendable;
    out.WriteString(verb.Name, kNetMaxVerbNameBytes);
    out.WriteU8(static_cast<std::uint8_t>(arguments.Size()));
    for (std::size_t slot = 0; slot < fields.size(); ++slot)
        if (const NetEncodeResult wrote = NetWriteAuthoredValue(out, names, arguments.At(slot),
                                                              fields[slot].Reference.OmitUnreplicated);
            wrote != NetEncodeResult::Ok)
            return wrote;
    return out.Overflowed() ? NetEncodeResult::Unsendable : NetEncodeResult::Ok;
}

NetDecodeResult NetDecodeCosmeticVerb(std::span<const std::byte> bytes, const NetWireNames& names, NetCosmeticVerb& out)
{
    NetReader reader(bytes);
    std::uint8_t count = 0;
    if (!reader.ReadString(out.Verb, kNetMaxVerbNameBytes) || out.Verb.empty() || !reader.ReadU8(count)
        || count > kNetMaxVerbArguments)
        return NetDecodeResult::Malformed;
    out.Arguments.Resize(count);
    NetDecodeResult overall = NetDecodeResult::Ok;
    for (std::size_t slot = 0; slot < count; ++slot)
    {
        AuthoredValue value;
        const NetDecodeResult read = NetReadAuthoredValue(reader, names, value);
        if (read == NetDecodeResult::Malformed)
            return read;
        if (read == NetDecodeResult::Unknown)
            overall = read;
        out.Arguments.Set(slot, std::move(value));
    }
    return reader.AtEnd() ? overall : NetDecodeResult::Malformed;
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

VerbAdmission NetBindCosmeticVerb(const NetCosmeticVerb& verb, VerbKind kind, const VerbRegistry& verbs,
                                  CompiledVerbBinding& out)
{
    const VerbId id = verbs.Find(verb.Verb);
    const VerbDefinition* definition = verbs.IsLive(id) ? verbs.Get(id) : nullptr;
    if (definition == nullptr)
        return VerbAdmission::UnresolvedBinding;
    if (definition->Scope != AuthoredScope::Cosmetic)
        return VerbAdmission::ScopeMismatch;
    if (definition->Kind != kind)
        return VerbAdmission::KindMismatch;
    const std::vector<DataFieldSchema>& fields = definition->Arguments.Children;
    if (fields.size() != verb.Arguments.Size())
        return VerbAdmission::InvalidArguments;
    for (std::size_t slot = 0; slot < fields.size(); ++slot)
        if (!FitsDeclaredField(verb.Arguments.At(slot), fields[slot]))
            return VerbAdmission::InvalidArguments;
    out = {};
    out.Catalog = verbs.Catalog();
    out.Verb = id;
    out.Revision = verbs.Revision(id);
    out.Constants = verb.Arguments;
    return VerbAdmission::Accepted;
}

VerbAdmission NetRunCosmeticVerb(const NetCosmeticVerb& verb, VerbDispatcher& dispatcher)
{
    CompiledVerbBinding binding;
    if (const VerbAdmission bound = NetBindCosmeticVerb(verb, VerbKind::Instant, dispatcher.Registry(), binding);
        bound != VerbAdmission::Accepted)
        return bound;
    return dispatcher.Invoke(binding, {}, { .Scope = AuthoredScope::Cosmetic }).Status;
}
