#include <logic/ResponseAssetHolds.h>

#include <core/assets/AssetStoreTable.h>
#include <logic/ResponseSet.h>

#include <span>
#include <string>

void ResponseAssetHolds::Attach(std::uint64_t set)
{
    const ResponseSetKey key{ set };
    const std::span<const std::string> named = Sets.NamedAssets(key);
    if (named.empty())
        return;
    HeldSet& held = Held[key];
    ++held.Holders;
    held.Assets.resize(named.size());
    for (std::size_t i = 0; i < named.size(); ++i)
    {
        if (held.Assets[i].Token != 0)
            continue;
        AssetLease lease = Stores.TryAcquireResident(named[i]);
        const AssetType kind = lease.Type();
        held.Assets[i] = { .Kind = kind, .Token = lease.Relinquish() };
    }
}

void ResponseAssetHolds::Detach(std::uint64_t set)
{
    const auto found = Held.find(ResponseSetKey{ set });
    if (found == Held.end() || --found->second.Holders > 0)
        return;
    for (const HeldAsset& asset : found->second.Assets)
        if (IAssetStore* store = Stores.Find(asset.Kind, AssetArity::Single))
            store->ReleaseToken(asset.Token);
    Held.erase(found);
}
