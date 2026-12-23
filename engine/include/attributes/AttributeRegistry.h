#pragma once

#include <attributes/AttributeId.h>

#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Attributes whose resolved values bound another's Base and Current, beside its
// constant range: Health within MaxHealth. Invalid ids bound nothing.
struct AttributeBounds
{
    AttributeId Lower;
    AttributeId Upper;

    [[nodiscard]] bool IsSet() const { return Lower.IsValid() || Upper.IsValid(); }
    friend bool operator==(const AttributeBounds&, const AttributeBounds&) = default;
};

//=============================================================================
// AttributeRegistry
//
// Data-driven attribute definitions: name, clamp range, bounds, thresholds and
// default base value.
// Installed as a world resource; serialization resolves names<->ids through it
// so persisted scenes survive registration-order changes. Heap-backed by design
// (one instance, not per-entity); the per-entity values live in AttributeSet.
//=============================================================================
class AttributeRegistry
{
public:
    AttributeRegistry();

    // Registers an attribute by name. Re-registering an existing name returns the
    // existing id and ignores the new parameters (first registration wins).
    // Returns an invalid id for an empty name.
    AttributeId RegisterAttribute(std::string_view name,
                                  float min = std::numeric_limits<float>::lowest(),
                                  float max = std::numeric_limits<float>::max(),
                                  float defaultBase = 0.0f);

    [[nodiscard]] AttributeId FindAttribute(std::string_view name) const;
    [[nodiscard]] std::string_view GetName(AttributeId id) const;
    [[nodiscard]] bool IsKnown(AttributeId id) const;
    // Its name's wire key, which names the same attribute on every machine; zero
    // for an unknown id. A key two names share finds nothing.
    [[nodiscard]] std::uint32_t WireKey(AttributeId id) const;
    [[nodiscard]] AttributeId FindByWireKey(std::uint32_t key) const;

    [[nodiscard]] float Min(AttributeId id) const;
    [[nodiscard]] float Max(AttributeId id) const;
    [[nodiscard]] float DefaultBase(AttributeId id) const;

    // Clamp `value` to the attribute's [min, max]; returns value unchanged for
    // an unknown id.
    [[nodiscard]] float Clamp(AttributeId id, float value) const;

    // False for an unknown id, a bound that names itself or an unknown attribute,
    // or one that would make a cycle; the bounds it had stand.
    bool SetBounds(AttributeId id, AttributeBounds bounds);
    [[nodiscard]] AttributeBounds Bounds(AttributeId id) const;
    // The attributes with bounds, each after every attribute that bounds it.
    [[nodiscard]] std::span<const AttributeId> BoundOrder() const { return Bounded; }
    // Whether some attribute is bounded by this one, as MaxHealth bounds Health.
    [[nodiscard]] bool BoundsAnother(AttributeId id) const;

    // The values whose crossing a settle reports, sorted and without repeats.
    // False for an unknown id or a value that is not finite.
    bool SetThresholds(AttributeId id, std::span<const float> thresholds);
    [[nodiscard]] std::span<const float> Thresholds(AttributeId id) const;
    [[nodiscard]] bool WatchesThresholds() const { return Watched > 0; }

    [[nodiscard]] std::size_t Size() const;

private:
    struct AttributeDef
    {
        std::string Name;
        float Min = std::numeric_limits<float>::lowest();
        float Max = std::numeric_limits<float>::max();
        float DefaultBase = 0.0f;
        AttributeBounds Bounds;
        std::vector<float> Thresholds;
    };

    // Whether `from`'s limits depend on `to`, through any chain of bounds.
    [[nodiscard]] bool DependsOn(AttributeId from, AttributeId to) const;
    void OrderBounded();

    std::vector<AttributeDef> Attrs;                       // [0] is a dummy: id 0 is invalid
    std::unordered_map<std::string, AttributeId> IdsByName;
    std::unordered_map<std::uint32_t, AttributeId> IdsByWireKey;
    std::vector<AttributeId> Bounded;
    std::vector<bool> Bounding;
    std::size_t Watched = 0;
};
