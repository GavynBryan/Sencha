#pragma once

#include "presenters/ContentPicture.h"
#include "render/EditorLineSegment.h"

#include <render/ColoredVertex.h>

#include <vector>

// What is drawn over the character on the stage: fills and strokes in the world, dots and words on its picture.
struct AnimationStageMarks
{
    std::vector<ColoredVertex> Fills;
    std::vector<EditorLineSegment> Strokes;
    std::vector<PictureDot> Dots;
    std::vector<PictureLabel> Labels;
};
