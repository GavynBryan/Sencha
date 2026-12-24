#pragma once

#include <authored/AuthoredValueDesc.h>
#include <logic/steps/LogicStepKind.h>

#include <optional>
#include <string>
#include <vector>

struct AnnounceEventDesc
{
    std::string Event;
    // The entity it happens at: the producer's own unless it says another.
    std::optional<AuthoredValueDesc> At;
    std::vector<AuthoredArgumentDesc> With;
};

// For the kinds that announce: their description's body is an AnnounceEventDesc.
bool CompileAnnounceEvent(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                          CompiledLogicStep& out);
[[nodiscard]] LogicStepResult RunAnnounceEvent(const CompiledLogicStep& step, LogicStepRun& run);
