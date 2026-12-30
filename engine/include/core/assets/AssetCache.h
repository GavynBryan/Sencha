#pragma once

#include <core/assets/AssetStore.h>
#include <core/handle/ILifetimeOwner.h>
#include <core/handle/Owned.h>
#include <core/hash/TransparentStringHash.h>

#include <cassert>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

//=============================================================================
// AssetCache<TDerived, THandle, TEntry, TAssetType, TStore>
//
// CRTP base for path-keyed, ref-counted asset caches. Provides:
//   - Generational slot pool (Entries, FreeSlots)
//   - Path-based deduplication (PathLookup, ref-counting)
//   - Acquire / Release / AcquireOwned public interface
//   - ILifetimeOwner integration (Attach / Detach for RAII handles)
//   - the IAssetStore residency seam, keyed on TAssetType
//
// TAssetType is the kind this cache stores. Naming it is what lets generic
// orchestration hold a reference without knowing THandle: the lease carries
// the same token/owner pair the typed handle does. A cache that leaves it
// Unknown keeps its typed API and simply issues no leases.
//
// TStore is the store seam this cache implements: IAssetStore, or a refinement
// of it such as IAssetListStore, whose extra methods the derived cache then
// supplies itself.
//
// A cache resolves; it does not load. Entries arrive through the derived
// cache's own create/commit entry points, which the staged loaders call on
// the owner thread (docs/assets/pipeline.md, Decisions C and I). Acquire
// therefore only hands back something already registered under that path --
// a miss is a miss, not a synchronous file read on whatever thread asked.
//
// The derived class must supply two static-dispatch hooks by implementing
// these methods (called through CRTP -- no virtual dispatch):
//
//   // Release any resources held by `entry` (GPU teardown, etc.).
//   // Called when the refcount reaches zero or on destruction.
//   void OnFree(TEntry& entry);
//
//   // Return true if this slot is occupied (entry has been successfully
//   // loaded and not yet freed). Used by Resolve() to reject stale handles
//   // that point at a freed-but-not-yet-reused slot.
//   bool IsEntryLive(const TEntry& entry) const;
//
// THandle requirements (satisfied by every Handle<Tag>):
//   - bool IsValid() const
//   - uint32_t Index / Generation fields, aggregate-initializable as
//     THandle{ index, generation }
//
// TEntry requirements:
//   - uint32_t  Generation = 0
//   - uint32_t  RefCount   = 0
//   - std::string PathKey  (empty for non-path entries)
//=============================================================================


template<typename TDerived,
         typename THandle,
         typename TEntry,
         AssetType TAssetType = AssetType::Unknown,
         typename TStore = IAssetStore>
class AssetCache : public ILifetimeOwner, public TStore
{
    static_assert(std::is_base_of_v<IAssetStore, TStore>);

public:
    // -- Resolve an already-registered path -----------------------------------
    //
    // Deduplicated: identical paths return the same handle, and RefCount is
    // incremented on every call. Returns an invalid handle when nothing has
    // been committed under that path yet.
    [[nodiscard]] THandle Acquire(std::string_view path)
    {
        auto it = PathLookup.find(path);
        if (it == PathLookup.end())
            return {};

        THandle handle = it->second;
        if (TEntry* entry = Resolve(handle))
            ++entry->RefCount;
        return handle;
    }

    // RAII variant. Same semantics as Acquire(); wraps the handle in an
    // Owned<THandle> that calls Release() automatically on destruction.
    [[nodiscard]] Owned<THandle> AcquireOwned(std::string_view path)
    {
        THandle handle = Acquire(path);
        if (!handle.IsValid())
            return {};

        // Acquire() already incremented RefCount -- skip Attach to avoid double-counting.
        return Owned<THandle>(this, handle, Owned<THandle>::NoAttach);
    }

    void Retain(THandle handle)
    {
        if (TEntry* entry = Resolve(handle))
            ++entry->RefCount;
    }

    // Decrement the refcount. Frees resources and returns the slot to the pool
    // when the count reaches zero. Calling Release on an invalid handle is a no-op.
    void Release(THandle handle)
    {
        TEntry* entry = Resolve(handle);
        if (!entry) return;

        assert(entry->RefCount > 0 && "AssetCache: Release called on zero-refcount entry");
        if (entry->RefCount == 0) return;

        --entry->RefCount;
        if (entry->RefCount > 0) return;

        FreeEntry(HandleIndex(handle), *entry);
    }

    // -- IAssetStore ----------------------------------------------------------

    [[nodiscard]] AssetType Type() const override { return TAssetType; }

    [[nodiscard]] bool IsResident(std::string_view path) const override
    {
        return FindRegisteredHandle(path).IsValid();
    }

    [[nodiscard]] AssetLease TryAcquireLease(std::string_view path) override
    {
        if constexpr (TAssetType == AssetType::Unknown)
        {
            return {};
        }
        else
        {
            // Adopt, not Retain: FindRegisteredHandle already took the
            // reference the lease is going to own.
            THandle handle = FindRegisteredHandle(path, /*addRef*/ true);
            if (!handle.IsValid())
                return {};

            return AssetLease::Adopt(TAssetType, *this, handle.ToToken());
        }
    }

    void RetainToken(uint64_t token) override
    {
        Retain(THandle::FromToken(token));
    }

    void ReleaseToken(uint64_t token) override
    {
        Release(THandle::FromToken(token));
    }

    [[nodiscard]] std::string_view GetPath(uint64_t token) const override
    {
        return GetRegisteredPath(THandle::FromToken(token));
    }

protected:
    [[nodiscard]] THandle FindRegisteredHandle(std::string_view path, bool addRef = false)
    {
        auto it = PathLookup.find(path);
        if (it == PathLookup.end())
            return {};

        THandle handle = it->second;
        if (TEntry* entry = Resolve(handle))
        {
            if (addRef)
                ++entry->RefCount;
            return handle;
        }

        PathLookup.erase(it);
        return {};
    }

    [[nodiscard]] THandle FindRegisteredHandle(std::string_view path) const
    {
        auto it = PathLookup.find(path);
        if (it == PathLookup.end())
            return {};

        return Resolve(it->second) ? it->second : THandle{};
    }

    [[nodiscard]] std::string_view GetRegisteredPath(THandle handle) const
    {
        const TEntry* entry = Resolve(handle);
        return entry ? std::string_view(entry->PathKey) : std::string_view{};
    }

    [[nodiscard]] THandle AllocNamedHandle(std::string_view path, TEntry entry)
    {
        if (path.empty())
            return AllocHandle(std::move(entry));

        if (THandle existing = FindRegisteredHandle(path, true); existing.IsValid())
            return existing;

        const std::string key(path);
        THandle handle = AllocHandle(std::move(entry));
        if (handle.IsValid())
        {
            Resolve(handle)->PathKey = key;
            PathLookup.emplace(key, handle);
        }
        return handle;
    }

    template <typename Fn>
    void ForEachLive(Fn&& fn) const
    {
        for (std::size_t i = 1; i < Entries.size(); ++i)
            if (Derived().IsEntryLive(Entries[i]))
                fn(Entries[i]);
    }

    // Called by the derived destructor to free all live entries.
    void FreeAllEntries()
    {
        for (size_t i = 1; i < Entries.size(); ++i)
        {
            TEntry& entry = Entries[i];
            if (Derived().IsEntryLive(entry))
                Derived().OnFree(entry);
        }
    }

    // AllocHandle is protected so derived classes can use it for non-path
    // creation paths (e.g. TextureCache::CreateFromImage).
    [[nodiscard]] THandle AllocHandle(TEntry entry)
    {
        uint32_t index = 0;
        entry.RefCount = 1;

        if (!FreeSlots.empty())
        {
            index = FreeSlots.back();
            FreeSlots.pop_back();

            // 32-bit generation: only the wrap-to-zero case needs guarding;
            // it is unreachable in practice (4 billion recycles of one slot).
            uint32_t gen = Entries[index].Generation + 1u;
            if (gen == 0u) gen = 1u;
            entry.Generation = gen;
            Entries[index] = std::move(entry);
        }
        else
        {
            index = static_cast<uint32_t>(Entries.size());
            entry.Generation = 1u;
            Entries.emplace_back(std::move(entry));
        }

        return MakeHandle(index, Entries[index].Generation);
    }

    [[nodiscard]] TEntry* Resolve(THandle handle)
    {
        if (!handle.IsValid()) return nullptr;
        const uint32_t index = HandleIndex(handle);
        const uint32_t gen   = HandleGeneration(handle);
        if (index == 0 || index >= Entries.size()) return nullptr;
        TEntry& entry = Entries[index];
        if (entry.Generation != gen || !Derived().IsEntryLive(entry)) return nullptr;
        return &entry;
    }

    [[nodiscard]] const TEntry* Resolve(THandle handle) const
    {
        if (!handle.IsValid()) return nullptr;
        const uint32_t index = HandleIndex(handle);
        const uint32_t gen   = HandleGeneration(handle);
        if (index == 0 || index >= Entries.size()) return nullptr;
        const TEntry& entry = Entries[index];
        if (entry.Generation != gen || !Derived().IsEntryLive(entry)) return nullptr;
        return &entry;
    }

    // Slot 0 is permanently reserved so that a zero-index handle is always
    // invalid. Derived constructors must call this once during setup.
    void ReserveNullSlot()
    {
        assert(Entries.empty() && "ReserveNullSlot must be called before any entries are added");
        Entries.emplace_back();
    }

private:
    // ILifetimeOwner -- called by Owned on construction / destruction.
    void Attach(uint64_t token) override
    {
        if (TEntry* entry = Resolve(THandle::FromToken(token)))
            ++entry->RefCount;
    }

    void Detach(uint64_t token) override
    {
        Release(THandle::FromToken(token));
    }

    void FreeEntry(uint32_t index, TEntry& entry)
    {
        if (!entry.PathKey.empty())
            PathLookup.erase(entry.PathKey);

        // OnFree still reads the path the entry was registered under.
        Derived().OnFree(entry);
        entry.PathKey.clear();

        // Generation stays so the next AllocHandle can bump it.
        entry.RefCount = 0;
        FreeSlots.push_back(index);
    }

    [[nodiscard]] static THandle MakeHandle(uint32_t index, uint32_t generation)
    {
        return THandle{ index, generation };
    }

    [[nodiscard]] static uint32_t HandleIndex(THandle handle) { return handle.Index; }
    [[nodiscard]] static uint32_t HandleGeneration(THandle handle) { return handle.Generation; }

    TDerived& Derived() { return static_cast<TDerived&>(*this); }
    const TDerived& Derived() const { return static_cast<const TDerived&>(*this); }

    std::vector<TEntry>                          Entries;
    std::vector<uint32_t>                        FreeSlots;
    std::unordered_map<std::string, THandle, TransparentStringHash, std::equal_to<>> PathLookup;
};
