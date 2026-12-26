#pragma once

#include "vocabulary/AuthoringNames.h"

#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/VerbBinding.h>
#include <authored/VerbRegistry.h>
#include <ecs/World.h>

#include <cstddef>
#include <string>
#include <vector>

class AssetRegistry;
class DataAssetCache;
class Game;
struct RuntimeAssets;

//=============================================================================
// VocabularyCatalog
//
// What an author can name, and whether what they named resolves: the engine's
// and a loaded game module's components, verbs, queries and events, and each
// record of a binding asset held against the verbs.
//
// A metadata World and nothing else. It carries the catalog and the vocabulary
// registries a module's hook is entitled to fill, and no dispatcher -- there is
// nothing here that can run, which is the point: the previewer offers and
// checks a vocabulary without acquiring the ability to quit the application
// because a module declared the name.
//
// GUI-free, so a test drives it the way a panel does. The World must be
// destroyed before the module whose hook filled it is unmapped; the owner
// orders its members accordingly.
//=============================================================================
class VocabularyCatalog
{
public:
    VocabularyCatalog();

    // Replays the module's declarations into this catalog. Registration only:
    // the module's runtime is never started. Errors the module's declarations
    // produced are kept for Errors().
    void InstallModuleVocabulary(Game& game);
    // The tags, attributes, effects and abilities the mounted content declares,
    // as every editor document gets them.
    void DeclareContent(RuntimeAssets& assets);

    [[nodiscard]] const VerbRegistry& Verbs() const;
    [[nodiscard]] const AuthoredQueryRegistry& Queries() const;
    // What is declared, with nothing to read yet.
    [[nodiscard]] AuthoringNames Declared() const;
    // Every registry named here, for resolving content against what it names.
    [[nodiscard]] const World& Names() const { return Metadata; }
    [[nodiscard]] std::span<const std::string> Errors() const { return Diagnostics; }

    struct VerbRow
    {
        std::string Name;
        std::string DisplayName;
        std::string Category;
        std::string Provider;
        std::size_t ArgumentCount = 0;
        VerbKind Kind = VerbKind::Instant;
        AuthoredScope Scope = AuthoredScope::Gameplay;
        AuthoredPrediction Prediction = AuthoredPrediction::AuthorityOnly;
    };
    // Every live verb and lease, in catalog order.
    [[nodiscard]] std::vector<VerbRow> ListVerbs() const;

    struct QueryRow
    {
        std::string Name;
        std::string DisplayName;
        std::string Provider;
        std::size_t ArgumentCount = 0;
    };
    [[nodiscard]] std::vector<QueryRow> ListQueries() const;

    struct EventRow
    {
        std::string Name;
        std::string DisplayName;
        std::string SourceComponent;
        std::string Provider;
        std::size_t PayloadCount = 0;
    };
    [[nodiscard]] std::vector<EventRow> ListEvents() const;

    struct BindingRow
    {
        std::string Key;
        std::string VerbName;
        bool Resolved = false;
        // Whether every asset reference was checked against real metadata. A
        // resolved row that was not is a row the runtime may still refuse, and
        // an inspector says so rather than calling it good.
        bool ReferencesChecked = true;
        // The first reason it did not resolve, when it did not.
        std::string Error;
    };
    // Compiles each record against this catalog and reports the outcome. The
    // records are untouched: an unresolved binding is content to inspect. The
    // asset metadata is the previewer's mounted stack when it has one; without
    // it, references compile on their form and the rows say so.
    [[nodiscard]] std::vector<BindingRow> Inspect(const VerbBindingLibrary& library,
                                                  const AssetRegistry* assets = nullptr,
                                                  const DataAssetCache* dataAssets = nullptr) const;

private:
    // Moves refused declarations into Diagnostics and clears the catalogs.
    void TakeInstallationErrors();

    World Metadata;
    std::vector<std::string> Diagnostics;
};
