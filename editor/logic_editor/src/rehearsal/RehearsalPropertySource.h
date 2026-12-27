#pragma once

#include "properties/PropertySource.h"
#include "rehearsal/LogicRehearsal.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class DataDocumentStore;

// A part of a rehearsal's card.
class RehearsalPropertySource : public CommitOnlyPropertySource
{
public:
    // `rehearsal` is null while there is none, which it may be from one call to the next.
    RehearsalPropertySource(const std::shared_ptr<LogicRehearsal>& rehearsal, const DataDocumentStore& documents)
        : Rehearsal(rehearsal)
        , Documents(documents)
    {
    }

    [[nodiscard]] std::vector<std::string> Candidates(std::string_view key) const override;

protected:
    // "1.50 s". Only while there is a rehearsal.
    [[nodiscard]] std::string SecondsText(std::uint64_t tick) const;

    const std::shared_ptr<LogicRehearsal>& Rehearsal;

private:
    const DataDocumentStore& Documents;
};
