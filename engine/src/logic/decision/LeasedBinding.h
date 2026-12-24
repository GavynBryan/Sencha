#pragma once

#include <assets/data/DataAssetLease.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

enum class LeasedBindingStep
{
    NotLoaded,
    Unchanged,
    // Bound again, or tried to: the binding says which.
    Rebound,
};

// A data asset and what it is bound into: bound once the asset has loaded, and again
// whenever the asset or anything it was bound against moves.
template <typename Desc, typename Binding>
class LeasedBinding
{
public:
    LeasedBinding() = default;
    LeasedBinding(std::string_view path, std::string_view type, Binding unbound = {})
        : Lease(path, type)
        , Bound(std::move(unbound))
    {
    }

    // `against` and `environment` are the binding's own bind arguments.
    template <typename Against, typename Environment>
    LeasedBindingStep Update(RuntimeAssets& assets, const Against& against, const Environment& environment,
                             std::vector<std::string>& errors)
    {
        if (Tried)
            return Bound.Refresh(assets.DataAssets, against, environment, errors) ? LeasedBindingStep::Rebound
                                                                                  : LeasedBindingStep::Unchanged;
        // The registry makes a new catalog when any asset is added or edited: until then the load fails the same way.
        std::shared_ptr<const AssetCatalog> catalog = assets.Registry.CatalogSnapshot();
        if (FailedIn == catalog)
            return LeasedBindingStep::NotLoaded;
        (void)Lease.Get(assets.Assets, assets.DataAssets);
        if (!Lease.Handle().IsValid())
        {
            FailedIn = std::move(catalog);
            return LeasedBindingStep::NotLoaded;
        }
        // A file of another type has loaded: binding it says so.
        FailedIn.reset();
        Tried = true;
        (void)Bound.BindFrom(assets.DataAssets, Lease.Handle(), against, environment, errors);
        return LeasedBindingStep::Rebound;
    }

    [[nodiscard]] const Binding& Get() const { return Bound; }

private:
    DataAssetLease<Desc> Lease;
    Binding Bound;
    bool Tried = false;
    std::shared_ptr<const AssetCatalog> FailedIn;
};
