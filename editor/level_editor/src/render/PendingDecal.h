#pragma once

#include "document/DecalPlacement.h"

#include <core/assets/AssetLease.h>

#include <string>
#include <vector>

class AssetSystem;
class EditorDocument;
struct PendingPlacement;

// The decal a placement would put down, as the solid view shows it before the click: docs/editor/placement.md. Its
// material stays loaded until another one is pending.
class PendingDecal
{
public:
    explicit PendingDecal(AssetSystem& assets) : Assets(assets) {}

    // Adds to the visible decals exactly what placing it would make. Nothing when no decal is pending, or a refused one.
    void AddTo(std::vector<DecalPlacement>& shown, const PendingPlacement* pending, const EditorDocument& document);

private:
    AssetSystem& Assets;
    std::string MaterialPath;
    AssetLease Material;
};
