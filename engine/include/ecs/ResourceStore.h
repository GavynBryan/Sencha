#pragma once

#include <cassert>
#include <cstddef>
#include <memory>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

// Owns type-indexed singleton resources; destroys in reverse insertion order and
// nulls each slot before running its deleter so teardowns never observe UAF pointers.
class ResourceStore
{
public:
    ResourceStore() = default;
    ~ResourceStore() { Clear(); }

    ResourceStore(const ResourceStore&) = delete;
    ResourceStore& operator=(const ResourceStore&) = delete;

    ResourceStore(ResourceStore&& other) noexcept
        : Slots(std::move(other.Slots))
        , IndexByType(std::move(other.IndexByType))
    {
        other.Slots.clear();
        other.IndexByType.clear();
    }

    ResourceStore& operator=(ResourceStore&& other) noexcept
    {
        if (this != &other)
        {
            Clear();
            Slots = std::move(other.Slots);
            IndexByType = std::move(other.IndexByType);
            other.Slots.clear();
            other.IndexByType.clear();
        }
        return *this;
    }

    template <typename T, typename... Args>
    T& Add(Args&&... args)
    {
        const TypeKey& key = KeyOf<T>();
        assert(!IndexByType.contains(key) && "Resource already registered");
        auto owned = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = owned.get();
        const std::size_t slotIndex = Slots.size();
        IndexByType.emplace(key, slotIndex);
        try
        {
            Slots.push_back(Slot{ raw, [](void* p) { delete static_cast<T*>(p); } });
        }
        catch (...)
        {
            IndexByType.erase(key);
            throw;
        }
        owned.release();
        return *raw;
    }

    template <typename T>
    T& Set(T value)
    {
        if (T* existing = TryGet<T>())
        {
            *existing = std::move(value);
            return *existing;
        }
        return Add<T>(std::move(value));
    }

    template <typename T, typename... Args>
    T& Ensure(Args&&... args)
    {
        if (T* existing = TryGet<T>())
            return *existing;
        return Add<T>(std::forward<Args>(args)...);
    }

    template <typename T>
    T& Get()
    {
        T* found = TryGet<T>();
        assert(found != nullptr && "Resource not registered");
        return *found;
    }

    template <typename T>
    const T& Get() const
    {
        const T* found = TryGet<T>();
        assert(found != nullptr && "Resource not registered");
        return *found;
    }

    template <typename T>
    T* TryGet()
    {
        const auto it = IndexByType.find(KeyOf<T>());
        if (it == IndexByType.end())
            return nullptr;
        return static_cast<T*>(Slots[it->second].Instance);
    }

    template <typename T>
    const T* TryGet() const
    {
        const auto it = IndexByType.find(KeyOf<T>());
        if (it == IndexByType.end())
            return nullptr;
        return static_cast<const T*>(Slots[it->second].Instance);
    }

    template <typename T>
    bool Has() const
    {
        return TryGet<T>() != nullptr;
    }

    void Clear() noexcept
    {
        for (std::size_t i = Slots.size(); i > 0; --i)
        {
            Slot& slot = Slots[i - 1];
            void* instance = std::exchange(slot.Instance, nullptr);
            if (instance != nullptr && slot.Destroy != nullptr)
                slot.Destroy(instance);
        }
        Slots.clear();
        IndexByType.clear();
    }

private:
    // Hashing a type reads its whole name, so each type is hashed once.
    struct TypeKey
    {
        std::type_index Type;
        std::size_t Hash;

        bool operator==(const TypeKey& other) const { return Type == other.Type; }
    };

    struct KeptHash
    {
        std::size_t operator()(const TypeKey& key) const { return key.Hash; }
    };

    template <typename T>
    static const TypeKey& KeyOf()
    {
        static const TypeKey key{ typeid(T), std::type_index(typeid(T)).hash_code() };
        return key;
    }

    struct Slot
    {
        void* Instance = nullptr;
        void (*Destroy)(void*) = nullptr;
    };

    std::vector<Slot> Slots;
    std::unordered_map<TypeKey, std::size_t, KeptHash> IndexByType;
};
