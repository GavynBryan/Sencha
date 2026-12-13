#pragma once

#include <core/metadata/TypeSchema.h>
#include <ecs/ComponentId.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

// Frozen component registration and type-erased import recipe for one runtime World.
class WorldComponentSchema
{
public:
    struct Entry
    {
        ComponentTypeId Type;
        std::string_view Name;
        std::size_t Size = 0;
        std::size_t Alignment = 1;
        bool IsTag = false;
        bool AuthorityMaterialized = false;

        // Transitive DerivedComponents closure computed at Seal.
        std::vector<ComponentTypeId> Owed;

    private:
        std::vector<ComponentTypeId> DeclaredOwed;

        using RegisterFn = ComponentId (*)(World&);
        using DefaultsFn = bool (*)(std::span<std::byte>);

        RegisterFn Register = nullptr;
        DefaultsFn Defaults = nullptr;

        friend class WorldComponentSchema;
    };

    template <typename T>
    bool Add()
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "WorldComponentSchema components must be trivially copyable.");
        static_assert(alignof(T) <= kChunkBlockAlignment,
                      "Component alignment exceeds chunk block alignment.");
        assert(!Sealed_ && "Cannot add components after WorldComponentSchema::Seal");

        const ComponentTypeId type = ResolveComponentTypeId<T>();
        const std::size_t size = std::is_empty_v<T> ? 0 : sizeof(T);
        const std::size_t alignment = std::is_empty_v<T> ? 1 : alignof(T);
        const bool isTag = std::is_empty_v<T>;

        if (const Entry* existing = Find(type))
        {
            assert(existing->Size == size
                   && existing->Alignment == alignment
                   && existing->IsTag == isTag
                   && "ComponentTypeId collision in WorldComponentSchema");
            return false;
        }

        assert(Entries_.size() < MaxComponents
               && "WorldComponentSchema exceeds the 256-component budget");

        Entry entry;
        entry.Type = type;
        entry.Name = ResolveComponentName<T>();
        entry.Size = size;
        entry.Alignment = alignment;
        entry.IsTag = isTag;
        entry.AuthorityMaterialized = ComponentIsAuthorityMaterialized<T>;
        entry.Register = [](World& world) { return world.RegisterComponent<T>(); };
        entry.Defaults = [](std::span<std::byte> bytes) {
            if constexpr (std::is_empty_v<T>)
                return bytes.empty();
            else
            {
                if (bytes.size() != sizeof(T))
                    return false;
                const T value{};
                std::memcpy(bytes.data(), &value, sizeof(T));
                return true;
            }
        };
        entry.DeclaredOwed = ::DeclaredOwedIds<T>();

        IndexByType_.emplace(type, Entries_.size());
        Entries_.push_back(std::move(entry));
        return true;
    }

    void Seal()
    {
        assert(!Sealed_ && "WorldComponentSchema already sealed");
        assert(Entries_.size() <= MaxComponents);
        ComputeOwedClosures();
        Sealed_ = true;
    }

    void Apply(World& world) const
    {
        assert(Sealed_ && "Apply requires a sealed WorldComponentSchema");
        for (std::size_t index = 0; index < Entries_.size(); ++index)
        {
            [[maybe_unused]] const ComponentId assigned = Entries_[index].Register(world);
            assert(assigned == static_cast<ComponentId>(index)
                   && "World component registration order differs from sealed schema");
        }
    }

    bool WriteDefaultBytes(ComponentTypeId type, std::span<std::byte> bytes) const
    {
        const Entry* entry = Find(type);
        return entry != nullptr && entry->Defaults != nullptr && entry->Defaults(bytes);
    }

    bool ImportComponent(
        World& world,
        EntityId entity,
        ComponentTypeId type,
        std::span<const std::byte> bytes) const
    {
        assert(Sealed_ && "ImportComponent requires a sealed schema");
        const ComponentId id = ResolveBytes(world, type, bytes);
        if (id == InvalidComponentId || world.HasComponent(entity, id))
            return false;
        world.AddComponentRaw(entity, id, bytes.empty() ? nullptr : bytes.data(), bytes.size());
        return true;
    }

    bool InitializeComponent(
        World& world,
        EntityId entity,
        ComponentTypeId type,
        std::span<const std::byte> bytes) const
    {
        assert(Sealed_ && "InitializeComponent requires a sealed schema");
        const ComponentId id = ResolveBytes(world, type, bytes);
        return id != InvalidComponentId && world.InitializeComponentRaw(entity, id, bytes.data());
    }

    bool SetComponentBytes(
        World& world,
        EntityId entity,
        ComponentTypeId type,
        std::span<const std::byte> bytes) const
    {
        assert(Sealed_ && "SetComponentBytes requires a sealed schema");
        const ComponentId id = ResolveBytes(world, type, bytes);
        return id != InvalidComponentId && world.ReplaceComponentRaw(entity, id, bytes.data());
    }

    bool RemoveComponent(World& world, EntityId entity, ComponentTypeId type) const
    {
        assert(Sealed_ && "RemoveComponent requires a sealed schema");
        if (Find(type) == nullptr)
            return false;
        const ComponentId id = world.GetComponentIdByType(type);
        if (!world.HasComponent(entity, id))
            return false;
        world.RemoveComponentRaw(entity, id);
        return true;
    }

    [[nodiscard]] const Entry* Find(ComponentTypeId type) const
    {
        const auto it = IndexByType_.find(type);
        return it != IndexByType_.end() ? &Entries_[it->second] : nullptr;
    }

    [[nodiscard]] bool Contains(ComponentTypeId type) const { return IndexByType_.contains(type); }
    [[nodiscard]] bool IsSealed() const { return Sealed_; }
    [[nodiscard]] std::size_t Size() const { return Entries_.size(); }
    [[nodiscard]] std::size_t RemainingCapacity() const { return MaxComponents - Entries_.size(); }

    [[nodiscard]] std::span<const Entry> Entries() const
    {
        return { Entries_.data(), Entries_.size() };
    }

private:
    // InvalidComponentId when the schema or the World lacks the type, or the bytes are not one whole value.
    [[nodiscard]] ComponentId ResolveBytes(
        const World& world, ComponentTypeId type, std::span<const std::byte> bytes) const
    {
        const Entry* entry = Find(type);
        if (entry == nullptr || bytes.size() != entry->Size)
            return InvalidComponentId;
        return world.GetComponentIdByType(type);
    }

    void ComputeOwedClosures()
    {
        for (Entry& entry : Entries_)
        {
            std::vector<ComponentTypeId> pending = entry.DeclaredOwed;
            entry.Owed.clear();
            while (!pending.empty())
            {
                const ComponentTypeId next = pending.back();
                pending.pop_back();

                assert(next != entry.Type
                       && "A component's DerivedComponents closure includes itself.");
                if (next == entry.Type)
                    continue;

                if (std::find(entry.Owed.begin(), entry.Owed.end(), next) != entry.Owed.end())
                    continue;
                entry.Owed.push_back(next);

                if (const Entry* owed = Find(next))
                    pending.insert(pending.end(),
                                   owed->DeclaredOwed.begin(),
                                   owed->DeclaredOwed.end());
            }
            std::sort(entry.Owed.begin(), entry.Owed.end(),
                      [this](ComponentTypeId a, ComponentTypeId b) {
                          const std::size_t ia = IndexOf(a);
                          const std::size_t ib = IndexOf(b);
                          return ia != ib ? ia < ib : a.Value < b.Value;
                      });
        }
    }

    [[nodiscard]] std::size_t IndexOf(ComponentTypeId type) const
    {
        const auto it = IndexByType_.find(type);
        return it != IndexByType_.end() ? it->second : Entries_.size();
    }

    std::vector<Entry> Entries_;
    std::unordered_map<ComponentTypeId, std::size_t> IndexByType_;
    bool Sealed_ = false;
};
