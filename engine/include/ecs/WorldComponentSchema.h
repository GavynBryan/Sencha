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
        using BytesFn    = bool (*)(World&, EntityId, std::span<const std::byte>);
        using DefaultsFn = bool (*)(std::span<std::byte>);
        using RemoveFn   = bool (*)(World&, EntityId);

        RegisterFn Register   = nullptr;
        BytesFn    Import     = nullptr;
        BytesFn    Initialize = nullptr;
        BytesFn    Write      = nullptr;
        DefaultsFn Defaults   = nullptr;
        RemoveFn   Remove     = nullptr;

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
        entry.Import = [](World& world, EntityId entity, std::span<const std::byte> bytes) {
            if (world.HasComponent<T>(entity))
                return false;
            if constexpr (std::is_empty_v<T>)
            {
                if (!bytes.empty())
                    return false;
                world.AddComponent<T>(entity);
            }
            else
            {
                if (bytes.size() != sizeof(T))
                    return false;
                T value{};
                std::memcpy(&value, bytes.data(), sizeof(T));
                world.AddComponent<T>(entity, value);
            }
            return true;
        };
        entry.Initialize = [](World& world, EntityId entity, std::span<const std::byte> bytes) {
            if constexpr (std::is_empty_v<T>)
                return bytes.empty() && world.InitializeComponent<T>(entity);
            else
            {
                if (bytes.size() != sizeof(T))
                    return false;
                T value{};
                std::memcpy(&value, bytes.data(), sizeof(T));
                return world.InitializeComponent<T>(entity, value);
            }
        };
        entry.Write = [](World& world, EntityId entity, std::span<const std::byte> bytes) {
            if constexpr (std::is_empty_v<T>)
                return bytes.empty() && world.HasComponent<T>(entity);
            else
            {
                if (bytes.size() != sizeof(T))
                    return false;
                T value{};
                std::memcpy(&value, bytes.data(), sizeof(T));
                return world.ReplaceComponent<T>(entity, value);
            }
        };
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
        entry.Remove = [](World& world, EntityId entity) {
            if (!world.HasComponent<T>(entity))
                return false;
            world.RemoveComponent<T>(entity);
            return true;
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
        const Entry* entry = Find(type);
        return entry != nullptr && entry->Import != nullptr && entry->Import(world, entity, bytes);
    }

    bool InitializeComponent(
        World& world,
        EntityId entity,
        ComponentTypeId type,
        std::span<const std::byte> bytes) const
    {
        assert(Sealed_ && "InitializeComponent requires a sealed schema");
        const Entry* entry = Find(type);
        return entry != nullptr && entry->Initialize != nullptr && entry->Initialize(world, entity, bytes);
    }

    bool SetComponentBytes(
        World& world,
        EntityId entity,
        ComponentTypeId type,
        std::span<const std::byte> bytes) const
    {
        assert(Sealed_ && "SetComponentBytes requires a sealed schema");
        const Entry* entry = Find(type);
        return entry != nullptr && entry->Write != nullptr && entry->Write(world, entity, bytes);
    }

    bool RemoveComponent(World& world, EntityId entity, ComponentTypeId type) const
    {
        assert(Sealed_ && "RemoveComponent requires a sealed schema");
        const Entry* entry = Find(type);
        return entry != nullptr && entry->Remove != nullptr && entry->Remove(world, entity);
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
