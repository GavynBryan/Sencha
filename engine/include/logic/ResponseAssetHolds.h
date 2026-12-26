#pragma once

#include <core/assets/AssetRef.h>
#include <core/handle/ILifetimeOwner.h>
#include <logic/ResponseSetKey.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

class AssetStoreTable;
class ResponseSetStore;

// Keeps loaded the assets a response set names while anything holds the set: an entity that carries it, or a
// response of it that waits to run. A token is a ResponseSetKey's value. docs/gameplay/responses.md, "Lifetimes".
class ResponseAssetHolds final : public ILifetimeOwner
{
public:
    ResponseAssetHolds(const ResponseSetStore& sets, const AssetStoreTable& stores) : Sets(sets), Stores(stores) {}
    ResponseAssetHolds(const ResponseAssetHolds&) = delete;
    ResponseAssetHolds& operator=(const ResponseAssetHolds&) = delete;

    // Never loads: what is not resident yet is taken by a later holder that finds it so.
    void Attach(std::uint64_t set) override;
    void Detach(std::uint64_t set) override;

private:
    // A token rather than a lease: the World can outlast the stores, and then has none to give it back to.
    struct HeldAsset
    {
        AssetType Kind = AssetType::Unknown;
        std::uint64_t Token = 0;
    };

    struct HeldSet
    {
        std::size_t Holders = 0;
        // One for each asset the set names, in its order.
        std::vector<HeldAsset> Assets;
    };

    const ResponseSetStore& Sets;
    const AssetStoreTable& Stores;
    std::unordered_map<ResponseSetKey, HeldSet> Held;
};
