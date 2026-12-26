#pragma once

#include <assets/package/PackageWriter.h>

#include <vector>

struct RuntimeAssets;

// The order a content root's assets go into a package: first what no level needs, then a run
// for each level with what it needs and no earlier run has. A world's levels are its zones,
// nearest its start first (docs/assets/pipeline.md, "Package layout"). `mounted` has the root
// mounted, over whatever the root is played over.
[[nodiscard]] std::vector<PackagedRun> LayOutPackage(std::vector<ContentRootAsset> assets, const RuntimeAssets& mounted);
