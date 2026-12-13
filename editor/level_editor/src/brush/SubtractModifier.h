#pragma once

// Makes its brush a cutter: the brush stops being solid and every piece its
// stack produces is subtracted from the solid brushes it overlaps (document/
// BrushCuts.h). It has no parameters and no effect on the pieces themselves,
// so where it sits in the stack does not change the result; the stack editor
// keeps it last because that is how it reads.
struct SubtractModifier
{
};
