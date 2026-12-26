#pragma once

#include "render/EditorLineSegment.h"
#include "viewport/ViewportId.h"

#include <math/Vec.h>

#include <string>
#include <vector>

// What one view draws for the handles on offer: the lines a value is measured
// by, the knobs that change it, and the value beside the one being changed.
struct HandleMarks
{
    struct Knob
    {
        Vec3d World;
        bool Hot = false;
        bool OfAngle = false; // and not of a length
    };

    struct Readout
    {
        Vec3d World;
        std::string Text;
    };

    ViewportId Viewport;
    std::vector<EditorLineSegment> Strokes;
    std::vector<Knob> Knobs;
    std::vector<Readout> Readouts;
};
