#pragma once

#include <cstdint>
#include <string>
#include <utility>

// Counts what a workspace has had selected, for WorkspaceSelectionFacet::Revision.
class SelectionRevision
{
public:
    // The same number for as long as `subject` is asked about, and another for the next. A subject whose rows are
    // told by place says that place, so that nothing held on them lands on what moved there.
    [[nodiscard]] std::uint64_t Of(std::string subject)
    {
        if (Count == 0 || subject != Last)
            ++Count;
        Last = std::move(subject);
        return Count;
    }

private:
    std::string Last;
    std::uint64_t Count = 0;
};
