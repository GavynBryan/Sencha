#include <app/StagedSidecars.h>

#include <core/assets/AssetCatalog.h>
#include <core/assets/AssetContent.h>
#include <physics/CollisionFile.h>
#include <world/scene/SmapFormat.h>

#include <format>
#include <span>
#include <string_view>

namespace
{
// The asset `ref` names, decoded; absent, with a line in `faults`, when it cannot be.
template <typename T>
std::optional<T> StageSidecar(const AssetRef& ref, const AssetCatalog& catalog,
                              bool (*decode)(std::span<const std::byte>, T&, std::string*),
                              std::vector<std::string>& faults)
{
    const auto refuse = [&](std::string_view reason) {
        faults.push_back(std::format("'{}' was not loaded: {}", ref.Path, reason));
        return std::nullopt;
    };
    const AssetRecord* record = catalog.Find(ref);
    if (record == nullptr)
        return refuse("no mounted content root has it");
    if (record->Type != ref.Type)
        return refuse(std::format("it is a {}, not a {}", AssetTypeToString(record->Type), AssetTypeToString(ref.Type)));
    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(*record, bytes))
        return refuse("it cannot be read");
    T decoded;
    std::string error;
    if (!decode(bytes, decoded, &error))
        return refuse(error);
    return decoded;
}
} // namespace

StagedSidecars StageSidecars(const SmapSidecars& named, const AssetCatalog& catalog)
{
    StagedSidecars staged;
    if (named.Collision.has_value())
        staged.CollisionShape = StageSidecar(named.Collision->Shape, catalog, DecodeCollisionFile, staged.Faults);
    if (named.Probes.has_value())
        staged.Probes = StageSidecar(*named.Probes, catalog, DecodeProbeVolumeFile, staged.Faults);
    if (named.Navigation.has_value())
        staged.Navigation = StageSidecar(*named.Navigation, catalog, DecodeNavigationFile, staged.Faults);
    return staged;
}
