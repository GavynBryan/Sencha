#pragma once

#include <core/composition/Composition.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class DataDocument;
class JsonValue;
struct DataSchema;

// What a composed document inherits and which layer each of its values came from, asked by
// the paths its properties are keyed by. It reads the document it was made of, which outlives it.
class DataInheritance
{
public:
    // Nothing for a document that composes from no other.
    [[nodiscard]] static std::optional<DataInheritance> Of(const DataDocument& document, const DataSchema& schema);

    // The value at `path` without this document's own changes, or null.
    [[nodiscard]] const JsonValue* InheritedAt(std::string_view path) const;
    [[nodiscard]] const CompositionOrigin* OriginOf(std::string_view path) const;
    // Whether the document itself states, or takes away, anything of what is at `path`.
    [[nodiscard]] bool StatesWithin(std::string_view path) const;
    // Whether this document takes away what it inherits at `path`.
    [[nodiscard]] bool IsRemoved(std::string_view path) const;
    // The keys of the elements it takes away from the keyed list at `path`.
    [[nodiscard]] std::vector<std::string> RemovedKeysOf(std::string_view path) const;
    // Whether the fragments it includes disagree about `path`.
    [[nodiscard]] bool IsConflicted(std::string_view path) const;
    [[nodiscard]] std::span<const std::string> Includes() const { return IncludedPaths; }

private:
    DataInheritance(const CompositionReport& report, const JsonValue& inherited, const DataSchema& schema)
        : Report(&report)
        , Inherited(&inherited)
        , Schema(&schema)
    {
    }

    const CompositionReport* Report;
    const JsonValue* Inherited;
    const DataSchema* Schema;
    std::vector<std::string> IncludedPaths;
};

// "set here", "inherited from asset://...".
[[nodiscard]] std::string DataOriginText(const CompositionOrigin& origin);
// The same for everything at `path`: each place any of it comes from, once.
[[nodiscard]] std::string DataOriginsText(const CompositionProvenance& provenance, std::string_view path);
