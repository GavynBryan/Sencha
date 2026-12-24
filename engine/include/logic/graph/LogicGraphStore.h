#pragma once

#include <authored/AuthoredParameters.h>
#include <authored/BindingDependencyStamp.h>
#include <logic/graph/CompiledLogicGraph.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class AssetRegistry;
class DataAssetCache;
class World;

// One graph with one set of settings, as a World compiled it last.
struct StoredLogicGraph
{
    std::string Path;
    std::vector<AuthoredParameterValue> Settings;
    // Null when it does not compile; `Problems` says why.
    std::shared_ptr<const CompiledLogicGraph> Graph;
    std::vector<std::string> Problems;
    // Counts compiles; zero before the first.
    std::uint64_t Revision = 0;

private:
    friend class LogicGraphStore;
    VocabularyStamp Vocabulary;
    DataAssetStamps Data;
};

// The compiled graphs a World's entities run, one for each graph and settings, kept
// while anyone uses it.
class LogicGraphStore
{
public:
    struct Host
    {
        const World& Entities;
        const AssetRegistry* Assets = nullptr;
        const DataAssetCache* DataAssets = nullptr;
    };

    [[nodiscard]] std::shared_ptr<const StoredLogicGraph> Use(std::string_view path,
                                                              std::span<const AuthoredParameterValue> settings,
                                                              const Host& host);

    // Compiles again what no longer matches the words or the assets it was compiled
    // against, and forgets what nobody uses.
    void Refresh(const Host& host);

    [[nodiscard]] std::size_t Size() const { return Stored.size(); }

private:
    static void Compile(StoredLogicGraph& stored, const Host& host, const VocabularyStamp& vocabulary);

    std::vector<std::shared_ptr<StoredLogicGraph>> Stored;
};
