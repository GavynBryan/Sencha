#include "BrushCutProblems.h"

#include "LevelLocation.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"

#include <algorithm>
#include <format>

std::vector<Problem> BrushCutProblems(const EditorDocument& document, const DocumentRef& ref)
{
    const EditorScene& scene = document.GetScene();
    std::vector<Problem> problems;
    scene.Cuts().ForEachProblem([&](EntityId brush, const BrushCutReport& report) {
        problems.push_back({
            .Severity = BrushCutReportIsError(report) ? ProblemSeverity::Error : ProblemSeverity::Warning,
            .Message = report.Cutter.IsValid()
                ? std::format("{} {} ({})", EntityLabel(document, brush), BrushCutPreviewText(report),
                              EntityLabel(document, report.Cutter))
                : std::format("{} {}", EntityLabel(document, brush), BrushCutPreviewText(report)),
            .Location = EntityLocationKey(scene, report.Cutter.IsValid() ? report.Cutter : brush),
            .Document = ref,
        });
    });
    std::sort(problems.begin(), problems.end(), [](const Problem& a, const Problem& b) { return a.Message < b.Message; });
    return problems;
}
