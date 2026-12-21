#include <render/LightPassage.h>

#include <core/hash/Fnv1a.h>
#include <render/OpeningCut.h>

#include <algorithm>

LightPassage MakeLightPassage(const ApertureFrame& entryOpening, const ApertureFrame& exitOpening,
                              const Transform3f& lightsRoomToLitRoom)
{
    const auto halfThicknessOfCut = [](const ApertureFrame& opening) {
        return MakeOpeningCut(opening).NormalAndHalfThickness.W;
    };
    const float clearance = std::max(halfThicknessOfCut(entryOpening), halfThicknessOfCut(exitOpening));
    const auto frontOf = [clearance](const ApertureFrame& opening) {
        return Plane::FromNormalAndPoint(opening.Normal, opening.Origin + opening.Normal * clearance);
    };
    return LightPassage{
        .LightsRoomToLitRoom = lightsRoomToLitRoom,
        .EntryFrontInLightsRoom = frontOf(entryOpening),
        .ExitFrontInLitRoom = frontOf(exitOpening),
    };
}

void HashLightPassage(std::uint64_t& hash, const LightPassage& passage)
{
    HashFnv1aValue(hash, passage.LightsRoomToLitRoom.Position);
    HashFnv1aValue(hash, passage.LightsRoomToLitRoom.Rotation);
    HashFnv1aValue(hash, passage.EntryFrontInLightsRoom);
    HashFnv1aValue(hash, passage.ExitFrontInLitRoom);
}
