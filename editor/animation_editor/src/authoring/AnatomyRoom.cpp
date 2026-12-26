#include "authoring/AnatomyRoom.h"

#include <anatomy/AnatomyData.h>

#include <algorithm>
#include <format>
#include <string_view>

namespace
{
std::size_t Left(std::size_t most, std::size_t has)
{
    return most - std::min(most, has);
}

std::string NoRoomText(std::string_view what, std::size_t most, std::size_t room, std::size_t wanted)
{
    if (room == 0)
        return std::format("A body has at most {} {}s, and this one has them all.", most, what);
    return std::format("There is room for {} more {}{}, and this takes {}.", room, what, room == 1 ? "" : "s", wanted);
}
} // namespace

std::size_t ShapeCount(const AnatomyData& body)
{
    std::size_t shapes = 0;
    for (const AnatomyPart& part : body.Parts)
        shapes += part.Shapes.size();
    return shapes;
}

bool FitsInABody(const AnatomyData& body)
{
    return body.Parts.size() <= kMostAnatomyParts && ShapeCount(body) <= kMostBodyParts;
}

std::size_t RoomForShapes(const AnatomyData& body)
{
    return Left(kMostBodyParts, ShapeCount(body));
}

std::size_t RoomForParts(const AnatomyData& body)
{
    return std::min(Left(kMostAnatomyParts, body.Parts.size()), RoomForShapes(body));
}

std::string WhyNoRoomForShapes(const AnatomyData& body, std::size_t wanted)
{
    return NoRoomText("shape", kMostBodyParts, RoomForShapes(body), wanted);
}

std::string WhyNoRoomForParts(const AnatomyData& body, std::size_t wanted)
{
    const std::size_t parts = Left(kMostAnatomyParts, body.Parts.size());
    return parts <= RoomForShapes(body) ? NoRoomText("part", kMostAnatomyParts, parts, wanted)
                                        : WhyNoRoomForShapes(body, wanted);
}
