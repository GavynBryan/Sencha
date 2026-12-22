#include <math/DistanceFalloff.h>

#include <math/ResponseCurve.h>

float DistanceFalloff::StrengthAt(float distance) const
{
    return EvaluateResponseCurve({ .Shape = ResponseCurveShape::Linear,
                                   .Direction = ResponseCurveDirection::Falling,
                                   .Low = Inner,
                                   .High = Outer },
                                 distance);
}

std::string DistanceFalloff::Finish(DistanceFalloff& falloff)
{
    if (falloff.Outer <= falloff.Inner)
        return "the inner distance is not below the outer one";
    return {};
}
