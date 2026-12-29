#pragma once

#include <core/assets/AssetCache.h>
#include <core/handle/Owned.h>
#include <render/Material.h>
#include <render/TargetTextures.h>
#include <render/TextureHandle.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct MaterialEntry
{
    Material Value{};
    // RAII references to the textures this material's descriptor indices
    // point at. Releasing the material releases them. Type-erased through
    // ILifetimeOwner, so this header stays backend-free.
    std::vector<TextureCacheHandle> OwnedTextures;
    uint32_t Generation = 0;
    uint32_t RefCount = 0;
    std::string PathKey;
    bool Alive = false;
};

class MaterialCache;
using MaterialCacheHandle = Owned<MaterialHandle>;

//=============================================================================
// MaterialCache
//
// CPU-side material cache with stable string keys for scene serialization.
//=============================================================================
class MaterialCache final : public AssetCache<MaterialCache, MaterialHandle, MaterialEntry, AssetType::Material>
{
public:
    MaterialCache();
    ~MaterialCache() override;

    MaterialCache(const MaterialCache&) = delete;
    MaterialCache& operator=(const MaterialCache&) = delete;
    MaterialCache(MaterialCache&&) = delete;
    MaterialCache& operator=(MaterialCache&&) = delete;

    [[nodiscard]] MaterialHandle Create(const Material& material);
    [[nodiscard]] MaterialHandle Register(std::string_view name, const Material& material);

    // As Register, additionally transferring ownership of the texture
    // references the material's descriptor indices depend on. They are
    // released when the material entry is freed. If `name` already exists,
    // the existing handle is returned and `ownedTextures` is released
    // immediately (the existing entry already owns its own references).
    [[nodiscard]] MaterialHandle Register(std::string_view name,
                                          const Material& material,
                                          std::vector<TextureCacheHandle> ownedTextures);

    [[nodiscard]] MaterialHandle Acquire(std::string_view name);
    [[nodiscard]] MaterialCacheHandle AcquireOwned(std::string_view name);
    [[nodiscard]] MaterialHandle Find(std::string_view name) const;
    void Destroy(MaterialHandle handle);

    // Hot reload (Stage 6c): replaces the value and owned texture references of
    // an existing resident entry in place, keeping slot/generation/refcount/
    // handle. The previously-owned texture references release as the old vector
    // is replaced; a material has no GPU resource of its own. Returns false if
    // `path` has no live entry — nothing to swap, and `ownedTextures` releases
    // immediately on return.
    [[nodiscard]] bool ReloadInPlace(std::string_view path,
                                     const Material& material,
                                     std::vector<TextureCacheHandle> ownedTextures);

    // Not an arrival, as a reload is: a shader or pass not drawn before gets its pipeline at its first draw.
    void Change(MaterialHandle handle, const Material& material);

    [[nodiscard]] const Material* Get(MaterialHandle handle) const;
    [[nodiscard]] std::string_view GetName(MaterialHandle handle) const;
    // The loaded textures it keeps, in no order that names its slots. Valid until it is reloaded or let go.
    [[nodiscard]] std::span<const TextureCacheHandle> TexturesHeldBy(MaterialHandle handle) const;

    // Goes up when a material comes or is reloaded.
    [[nodiscard]] std::uint64_t Arrivals() const { return ArrivalCount; }
    template <typename Fn>
    void ForEach(Fn&& fn) const
    {
        ForEachLive([&](const MaterialEntry& entry) { fn(entry.Value); });
    }

    void UseShaders(const MaterialShaderCatalog& shaders) { ShaderTypes = &shaders; }
    [[nodiscard]] bool ResolvesShaders() const { return ShaderTypes != nullptr; }
    [[nodiscard]] const MaterialShaderCatalog& Shaders() const;

    // The targets a material texture slot may name (`target:NAME`). Here
    // because every material that names one and every pass that draws one
    // already reach this cache.
    [[nodiscard]] TargetTextureTable& TargetTextures() { return Targets; }
    [[nodiscard]] const TargetTextureTable& TargetTextures() const { return Targets; }

private:
    friend class AssetCache<MaterialCache, MaterialHandle, MaterialEntry, AssetType::Material>;

    void OnFree(MaterialEntry& entry);
    bool IsEntryLive(const MaterialEntry& entry) const;

    std::uint64_t ArrivalCount = 0;
    const MaterialShaderCatalog* ShaderTypes = nullptr;
    TargetTextureTable Targets;
};
