#pragma once

#include "project/ProjectFiles.h"
#include "workspaces/TreeOutline.h"

#include <span>
#include <string_view>
#include <vector>

// Content files as an explorer's outline, by name and keyed by asset path; `open` is the one in hand.
[[nodiscard]] std::vector<OutlineNode> ProjectFileNodes(std::span<const ProjectFile> files, std::string_view open);
