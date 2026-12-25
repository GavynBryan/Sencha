#pragma once

#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class AssetCatalog;

struct DataAssetCompileResult
{
    std::shared_ptr<const void> Value;
    std::vector<AssetRef> Dependencies;
    std::string Error;
    // Of Dependencies, those the value is of use without. One that does not load is told of and gone without.
    std::vector<AssetRef> OptionalDependencies{};

    [[nodiscard]] bool IsValid() const
    {
        return Value != nullptr && Error.empty();
    }
};

// Turns one subtype's authored `data` object into its compiled runtime value.
//
// Called only after the subtype's registered schema has accepted the document,
// so a compiler may rely on the shapes that schema guarantees. A subtype with
// no registered schema guarantees nothing, and its compiler sees whatever the
// file contained. Everything a compiler does not validate through its schema
// it must therefore check itself, including value kinds: these run inside the
// editor as well as the runtime, and a compiler that throws takes its host with
// it.
using CompileDataAssetFn =
    std::function<DataAssetCompileResult(const JsonValue& data)>;
using DataAssetResidentQueryFn = std::function<bool(std::string_view typeName)>;

// Adapts a compiler that collects every problem: (data, Desc&, errors) -> bool.
template <typename Desc, typename Compiler>
[[nodiscard]] CompileDataAssetFn CompileCollectingErrors(Compiler compile)
{
    return [compile = std::move(compile)](const JsonValue& data)
    {
        DataAssetCompileResult result;
        auto desc = std::make_shared<Desc>();
        std::vector<std::string> errors;
        if (!compile(data, *desc, errors))
        {
            for (const std::string& error : errors)
                result.Error += result.Error.empty() ? error : "; " + error;
            return result;
        }
        result.Value = std::move(desc);
        return result;
    };
}

struct DataAssetTypeRegistration
{
    std::string Name;
    uint32_t CurrentVersion = 1;
    CompileDataAssetFn Compile;
    // Shown to an author whose file predates CurrentVersion.
    std::string Migration = {};
};

// Compiles `data` with every asset reference in it read as the path its asset
// is now at (`catalog`), so a compiler only ever sees paths. The one way any
// host compiles a data asset.
[[nodiscard]] DataAssetCompileResult CompileDataAsset(const DataAssetTypeRegistration& registration,
                                                      const JsonValue& data,
                                                      const AssetCatalog& catalog);

class DataAssetTypeRegistry
{
public:
    [[nodiscard]] bool Register(DataAssetTypeRegistration registration);
    [[nodiscard]] bool Unregister(std::string_view name);

    [[nodiscard]] const DataAssetTypeRegistration* Find(std::string_view name) const;
    [[nodiscard]] std::span<const DataAssetTypeRegistration> Entries() const;

    void SetResidentQuery(DataAssetResidentQueryFn query)
    {
        HasResidentValues = std::move(query);
    }

private:
    std::vector<DataAssetTypeRegistration> Registrations;
    DataAssetResidentQueryFn HasResidentValues;
};
