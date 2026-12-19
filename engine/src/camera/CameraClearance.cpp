#include <camera/CameraClearance.h>

#include <algorithm>

Vec3d HoldClear(const CameraClearance& clearance, const Vec3d& eye)
{
    if (clearance.Distance <= 0.0f)
        return eye;
    const float missing = clearance.Distance - clearance.Boundary.SignedDistanceTo(eye);
    return eye + clearance.Boundary.Normal * std::max(0.0f, missing);
}
