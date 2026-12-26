#pragma once

#include <authored/AuthoredEventId.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/BindingDependencyStamp.h>
#include <core/assets/AssetRef.h>
#include <core/identity/Id.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>
#include <logic/ResponseAssetHolds.h>
#include <logic/ResponseListeners.h>
#include <logic/ResponseSetKey.h>
#include <logic/VerbSequenceKey.h>
#include <logic/VerbSequenceStore.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

class World;

// Response bindings as content spells them, shared by every entity authored
// alike, and what one World made of them. docs/gameplay/responses.md.

enum class ResponseCooldownScope : std::uint8_t
{
    // One cooldown for the binding, whoever's occurrence ran it.
    Binding,
    // One per instigator, the entity the occurrence's declaration names.
    Instigator,
};

// Where the event a binding answers happens.
enum class ResponseHearing : std::uint8_t
{
    // At the entity the binding belongs to.
    Self,
    // At the one placed entity the binding names.
    Entity,
    // At any entity in one of the slots of the entity the binding belongs to.
    Slot,
    Anywhere,
};

struct ResponseBindingDesc
{
    // The binding's identity: what overrides, verbs and remembered state name.
    std::string Key;
    std::uint64_t KeyHash = 0;
    // The hash of the binding's whole authored text. State survives a change
    // to the set only for bindings whose text did not change.
    std::uint64_t DefinitionHash = 0;
    // The declared event it answers; empty when the binding does not read.
    std::string On;
    ResponseHearing From = ResponseHearing::Self;
    PersistentEntityId FromEntity;
    std::string FromSlot;
    bool StartsEnabled = true;
    bool Once = false;
    float CooldownSeconds = 0.0f;
    ResponseCooldownScope CooldownScope = ResponseCooldownScope::Binding;
    VerbSequenceKey Sequence{};
};

struct CompiledResponseBinding
{
    // Invalid when `On` names no declared event: the binding never matches.
    AuthoredEventId Event{};
    std::uint16_t InstigatorMember = kNoAuthoredMember;
};

// A set's bindings in key order, and what the World made of each.
struct ResponseSetView
{
    std::span<const ResponseBindingDesc> Bindings;
    std::span<const CompiledResponseBinding> Compiled;
};

// One World's response sets by content key. An entry outlives every component
// that names it, as the sequence store's do.
class ResponseSetStore
{
public:
    // The bindings object: {"<key>": {"on": ..., "sequence": {...}, ...}, ...}.
    // Each binding's sequence is interned into `sequences` under its event, so
    // it compiles against that event's ports.
    [[nodiscard]] ResponseSetKey Intern(const JsonValue& bindings, VerbSequenceStore& sequences);

    [[nodiscard]] const JsonValue* Source(ResponseSetKey set) const;

    // In key order; empty for a key this store never interned.
    [[nodiscard]] std::span<const ResponseBindingDesc> Bindings(ResponseSetKey set) const;

    // Every asset its bindings name.
    [[nodiscard]] std::span<const AssetRef> NamedAssets(ResponseSetKey set) const;

    // Bit i: binding i is authored to start disabled.
    [[nodiscard]] std::uint32_t StartsDisabled(ResponseSetKey set) const;

    // Reads the event catalog's stamp once; Resolve compares against it. Call at
    // a pass boundary, before resolving.
    void Revalidate(const World& world);

    // The bindings and their compiled form, in key order, in one lookup; compiled
    // again only when the catalog moved since. Empty for a key this store never
    // interned.
    [[nodiscard]] ResponseSetView Resolve(ResponseSetKey set, const World& world);

    // The sets with a binding that answers an event somewhere other than at its
    // own entity, in the order interned.
    [[nodiscard]] std::span<const ResponseSetKey> ListeningElsewhere() const { return Elsewhere; }
    [[nodiscard]] bool ListensElsewhere(ResponseSetKey set) const;
    [[nodiscard]] const CatalogStamp& CompilesAgainst() const { return Current; }

    [[nodiscard]] std::span<const std::string> Diagnostics(ResponseSetKey set) const;
    [[nodiscard]] std::size_t Size() const { return Entries.size(); }

private:
    struct Entry
    {
        std::string Text;
        JsonValue Source;
        std::vector<ResponseBindingDesc> Bindings;
        std::vector<AssetRef> NamedAssets;
        std::vector<CompiledResponseBinding> Compiled;
        std::vector<std::string> ReadErrors;
        std::vector<std::string> Diagnostics;
        CatalogStamp CompiledAgainst;
        std::uint32_t StartsDisabled = 0;
        bool ListensElsewhere = false;
        bool Built = false;
    };

    void Compile(Entry& entry, const World& world);

    std::unordered_map<ResponseSetKey, Entry> Entries;
    std::vector<ResponseSetKey> Elsewhere;
    CatalogStamp Current;
    bool Revalidated = false;
};

// Every response sequence reads the entity it belongs to, then the entity the
// event happened at, then the payload its event declares.
inline constexpr std::array<SequencePort, 2> kResponsePorts = { {
    { "self", DataFieldKind::Entity },
    { "source", DataFieldKind::Entity },
} };

// The World's response definitions, created on first use.
struct ResponseDefinitions
{
    explicit ResponseDefinitions(const AssetStoreTable& stores) : Assets(Sets, stores) {}

    VerbSequenceStore Sequences{ kResponsePorts };
    ResponseSetStore Sets;
    ResponseListeners Listeners;
    ResponseAssetHolds Assets;

    // For as long as the entity carries the set.
    void StartAnswering(EntityId entity, ResponseSetKey set);
    void StopAnswering(EntityId entity, ResponseSetKey set);
};

[[nodiscard]] ResponseDefinitions& ResponseDefinitionsOf(World& world);

// {} -- a set with no bindings.
[[nodiscard]] JsonValue EmptyResponseBindings();

// Replaces the entity's bindings with the ones `bindings` spells. A binding
// whose key and text both survive keeps its state; one that is new or whose
// text changed starts as authored; one that is gone takes its state with it.
// False when the entity carries no Responses.
bool SetResponseBindings(World& world, EntityId entity, const JsonValue& bindings);

// The authored text of the entity's bindings, or null.
[[nodiscard]] const JsonValue* ResponseBindingsSource(const World& world, EntityId entity);

// The index of the binding keyed `key` in `bindings`, or -1.
[[nodiscard]] int FindResponseBinding(std::span<const ResponseBindingDesc> bindings, std::uint64_t keyHash);
[[nodiscard]] std::uint64_t ResponseKeyHash(std::string_view key);
