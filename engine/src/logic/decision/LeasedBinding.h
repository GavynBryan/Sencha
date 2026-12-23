#pragma once

#include <assets/data/DataAssetLease.h>
#include <assets/runtime/RuntimeAssets.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class LeasedBindingStep
{
    NotLoaded,
    Unchanged,
    // Bound again, or tried to: the binding says which.
    Moved,
};

// A data asset and what it is bound into: bound once the asset has loaded, and again
// whenever the asset or anything it was bound against moves.
template <typename Desc, typename Binding>
class LeasedBinding
{
public:
    LeasedBinding() = default;
    LeasedBinding(std::string_view path, std::string_view type)
        : Lease(path, type)
    {
    }

    // `against` and `environment` are the binding's own bind arguments.
    template <typename Against, typename Environment>
    LeasedBindingStep Update(RuntimeAssets& assets, const Against& against, const Environment& environment,
                             std::vector<std::string>& errors)
    {
        if (Tried)
            return Bound.Refresh(assets.DataAssets, against, environment, errors) ? LeasedBindingStep::Moved
                                                                                  : LeasedBindingStep::Unchanged;
        // A load that failed is tried again once there is something new to find, as stand-ins are.
        const std::uint64_t revision = assets.Registry.Revision();
        if (FailedAtRevision == revision)
            return LeasedBindingStep::NotLoaded;
        if (Lease.Get(assets.Assets, assets.DataAssets) == nullptr)
        {
            FailedAtRevision = revision;
            return LeasedBindingStep::NotLoaded;
        }
        Tried = true;
        (void)Bound.BindFrom(assets.DataAssets, Lease.Handle(), against, environment, errors);
        return LeasedBindingStep::Moved;
    }

    [[nodiscard]] const Binding& Get() const { return Bound; }

private:
    DataAssetLease<Desc> Lease;
    Binding Bound;
    bool Tried = false;
    std::optional<std::uint64_t> FailedAtRevision;
};
