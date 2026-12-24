#include <render/decal_marks/DecalMarkReport.h>

#include <core/logging/ReachedLimits.h>
#include <render/decal_marks/DecalMarks.h>

#include <format>
#include <string>

void DecalMarkReport::Note(const DecalMarkStats& update, Logger* log)
{
    static const std::string waiting = std::format("the marks that may wait to land ({})", kMostWaitingMarks);
    static const std::string detailed = std::format("the pieces one mark may have ({})", kMostPiecesInMark);
    const ReachedLimit limits[] = {
        { update.WentForRoom, "decals.max_pieces", "marks gone or not left for want of room" },
        { update.WentFromPile, "decals.max_overlap", "marks gone from under newer ones or not left on a pile" },
        { update.RefusedWaiting, waiting, "marks refused" },
        { update.RefusedDetailed, detailed, "marks refused, their surface being too detailed" },
    };
    LogReachedLimits(limits, Episodes, log);
}
