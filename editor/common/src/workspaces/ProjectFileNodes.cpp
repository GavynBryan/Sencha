#include "workspaces/ProjectFileNodes.h"

#include "text/PathLeaf.h"

#include <string>

std::vector<OutlineNode> ProjectFileNodes(std::span<const ProjectFile> files, std::string_view open)
{
    std::vector<OutlineNode> nodes;
    nodes.reserve(files.size());
    for (const ProjectFile& file : files)
        nodes.push_back({ .Key = file.AssetPath, .Label = std::string(PathLeaf(file.AssetPath)),
                          .Current = file.AssetPath == open });
    return nodes;
}
