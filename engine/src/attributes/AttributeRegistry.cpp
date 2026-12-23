#include <attributes/AttributeRegistry.h>

#include <core/hash/Fnv1a.h>

#include <algorithm>
#include <cmath>

AttributeRegistry::AttributeRegistry()
{
    Attrs.push_back(AttributeDef{}); // index 0 reserved so a zero id is invalid
}

AttributeId AttributeRegistry::RegisterAttribute(std::string_view name,
                                                 float min,
                                                 float max,
                                                 float defaultBase)
{
    if (name.empty())
        return AttributeId{};

    auto existing = IdsByName.find(std::string(name));
    if (existing != IdsByName.end())
        return existing->second;

    const AttributeId id{ static_cast<std::uint32_t>(Attrs.size()) };
    Attrs.push_back(AttributeDef{ std::string(name), min, max, defaultBase, {}, {} });
    IdsByName.emplace(Attrs.back().Name, id);
    if (const auto [key, inserted] = IdsByWireKey.emplace(NameWireKey(name), id); !inserted)
        key->second = AttributeId{};
    return id;
}

AttributeId AttributeRegistry::FindAttribute(std::string_view name) const
{
    auto it = IdsByName.find(std::string(name));
    return it == IdsByName.end() ? AttributeId{} : it->second;
}

std::string_view AttributeRegistry::GetName(AttributeId id) const
{
    return IsKnown(id) ? std::string_view(Attrs[id.Value].Name) : std::string_view{};
}

bool AttributeRegistry::IsKnown(AttributeId id) const
{
    return id.IsValid() && id.Value < Attrs.size();
}

float AttributeRegistry::Min(AttributeId id) const
{
    return IsKnown(id) ? Attrs[id.Value].Min : std::numeric_limits<float>::lowest();
}

float AttributeRegistry::Max(AttributeId id) const
{
    return IsKnown(id) ? Attrs[id.Value].Max : std::numeric_limits<float>::max();
}

float AttributeRegistry::DefaultBase(AttributeId id) const
{
    return IsKnown(id) ? Attrs[id.Value].DefaultBase : 0.0f;
}

float AttributeRegistry::Clamp(AttributeId id, float value) const
{
    if (!IsKnown(id))
        return value;
    const AttributeDef& def = Attrs[id.Value];
    return std::min(std::max(value, def.Min), def.Max);
}

bool AttributeRegistry::SetBounds(AttributeId id, AttributeBounds bounds)
{
    const auto admissible = [&](AttributeId bound) {
        return !bound.IsValid() || (IsKnown(bound) && bound != id && !DependsOn(bound, id));
    };
    if (!IsKnown(id) || !admissible(bounds.Lower) || !admissible(bounds.Upper))
        return false;
    Attrs[id.Value].Bounds = bounds;
    OrderBounded();
    return true;
}

AttributeBounds AttributeRegistry::Bounds(AttributeId id) const
{
    return IsKnown(id) ? Attrs[id.Value].Bounds : AttributeBounds{};
}

bool AttributeRegistry::DependsOn(AttributeId from, AttributeId to) const
{
    if (from == to)
        return true;
    const AttributeBounds& next = Attrs[from.Value].Bounds;
    return (next.Lower.IsValid() && DependsOn(next.Lower, to)) || (next.Upper.IsValid() && DependsOn(next.Upper, to));
}

bool AttributeRegistry::BoundsAnother(AttributeId id) const
{
    return id.Value < Bounding.size() && Bounding[id.Value];
}

void AttributeRegistry::OrderBounded()
{
    Bounded.clear();
    Bounding.assign(Attrs.size(), false);
    std::vector<bool> placed(Attrs.size(), false);
    const auto place = [&](auto& self, AttributeId id) -> void {
        if (!id.IsValid() || placed[id.Value])
            return;
        placed[id.Value] = true;
        const AttributeBounds& bounds = Attrs[id.Value].Bounds;
        self(self, bounds.Lower);
        self(self, bounds.Upper);
        if (!bounds.IsSet())
            return;
        Bounded.push_back(id);
        for (const AttributeId bound : { bounds.Lower, bounds.Upper })
            if (bound.IsValid())
                Bounding[bound.Value] = true;
    };
    for (std::uint32_t i = 1; i < Attrs.size(); ++i)
        place(place, AttributeId{ i });
}

bool AttributeRegistry::SetThresholds(AttributeId id, std::span<const float> thresholds)
{
    if (!IsKnown(id) || std::ranges::any_of(thresholds, [](float value) { return !std::isfinite(value); }))
        return false;
    std::vector<float>& stored = Attrs[id.Value].Thresholds;
    Watched -= stored.empty() ? 0 : 1;
    stored.assign(thresholds.begin(), thresholds.end());
    std::ranges::sort(stored);
    stored.erase(std::unique(stored.begin(), stored.end()), stored.end());
    Watched += stored.empty() ? 0 : 1;
    return true;
}

std::span<const float> AttributeRegistry::Thresholds(AttributeId id) const
{
    return IsKnown(id) ? std::span<const float>(Attrs[id.Value].Thresholds) : std::span<const float>{};
}

std::size_t AttributeRegistry::Size() const
{
    return Attrs.size() - 1;
}

std::uint32_t AttributeRegistry::WireKey(AttributeId id) const
{
    return IsKnown(id) ? NameWireKey(Attrs[id.Value].Name) : 0u;
}

AttributeId AttributeRegistry::FindByWireKey(std::uint32_t key) const
{
    const auto it = IdsByWireKey.find(key);
    return it != IdsByWireKey.end() ? it->second : AttributeId{};
}
