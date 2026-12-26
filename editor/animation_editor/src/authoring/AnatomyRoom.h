#pragma once

#include <cstddef>
#include <string>

struct AnatomyData;

[[nodiscard]] std::size_t ShapeCount(const AnatomyData& body);
// Whether it has no more parts and shapes than an anatomy loads with.
[[nodiscard]] bool FitsInABody(const AnatomyData& body);
[[nodiscard]] std::size_t RoomForShapes(const AnatomyData& body);
// How many more parts of one shape it can take.
[[nodiscard]] std::size_t RoomForParts(const AnatomyData& body);
// As somebody is told who asks for this many more shapes on the parts there are.
[[nodiscard]] std::string WhyNoRoomForShapes(const AnatomyData& body, std::size_t wanted);
// The same of parts, by whichever of parts and shapes there is less room for.
[[nodiscard]] std::string WhyNoRoomForParts(const AnatomyData& body, std::size_t wanted);
