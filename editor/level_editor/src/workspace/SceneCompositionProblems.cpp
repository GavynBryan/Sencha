#include "workspace/SceneCompositionProblems.h"

#include "document/EditorDocument.h"

#include <format>

std::vector<Problem> SceneCompositionProblems(const EditorDocument& document, const DocumentRef& ref)
{
    const SceneProjectionDiagnostics& found = document.GetProjectionDiagnostics();
    std::vector<Problem> problems;
    const auto report = [&](std::string message) {
        problems.push_back({ .Severity = ProblemSeverity::Error, .Message = std::move(message), .Document = ref });
    };
    if (!found.ResolveError.empty())
        report(found.ResolveError);
    for (const std::string& message : found.Composition)
        report(message);
    for (const std::string& path : found.DanglingOverrides)
        report(std::format("A change is made to something that is not there: {}", path));
    for (const std::string& path : found.MissingIds)
        report(std::format("A placed prefab has gained an object since it was placed: {}", path));
    return problems;
}
