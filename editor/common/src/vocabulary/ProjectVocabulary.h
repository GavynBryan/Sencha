#pragma once

#include "vocabulary/VocabularyCatalog.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

struct RuntimeAssets;

// What the project's content may name, once for every view of it: the engine's names, its game module's, and
// what its own content declares.
class ProjectVocabulary
{
public:
    // Declares the game module's; empty without one.
    using ModuleNames = std::function<void(VocabularyCatalog&)>;

    ProjectVocabulary(RuntimeAssets& assets, ModuleNames module)
        : Assets(assets)
        , Module(std::move(module))
    {
    }

    // Declared the first time they are asked for, and again after Forget.
    [[nodiscard]] const VocabularyCatalog& Names();
    // Content that declares names may have changed.
    void Forget();
    // A new one for each time the names were declared afresh.
    [[nodiscard]] std::uint64_t Revision() const { return Declared; }

private:
    RuntimeAssets& Assets;
    ModuleNames Module;
    std::unique_ptr<VocabularyCatalog> Catalog;
    std::uint64_t Declared = 1;
};
