#pragma once

#include <core/assets/AssetRef.h>
#include <world/scene/SmapFormat.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class ComponentSerializerRegistry;
class JsonValue;

// Every scene cook's output step: the scene's references and one level of .smat
// indirection plus `extraRefs`, named by id, compiled with the sidecars into the
// bytes of one .smap (docs/plans/sencha-level-editor/05-level-cook.md §5).
[[nodiscard]] bool CompileCookedScene(
    const JsonValue& cookedScene,
    std::span<const std::string> extraRefs,
    const SmapSidecars& sidecars,
    const PresentationSettingsLayer& presentation,
    const ComponentSerializerRegistry& serializers,
    const std::function<std::filesystem::path(std::string_view)>& physicalPathFor,
    std::vector<std::byte>& smap,
    std::string* error = nullptr);

// The id a cooked scene's dependency goes by: the one its reference names,
// else the one its file states, else its path's; a part's derives from its
// file's.
[[nodiscard]] AssetId CookedDependencyId(const AssetRef& ref,
                                         const std::function<std::filesystem::path(std::string_view)>& physicalPathFor);
