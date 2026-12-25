#include <anatomy/PosedAnatomyShapes.h>

#include <anatomy/AnatomyBinding.h>
#include <anim/AnimationClipSampling.h>

void PlaceAnatomyShapes(const AnatomyBinding& anatomy, const SkeletonData& skeleton, std::span<const Transform3f> pose,
                        const Vec3d& scale, std::vector<Mat4>& joints, std::vector<Transform3f>& places)
{
    BuildPosedModelTransforms(skeleton, pose, joints);
    // Transform3f's own product would scale along each joint's axes, not the entity's.
    const Mat4 grown = Mat4::MakeScale(scale);
    places.clear();
    for (const AnatomyBoundShape& shape : anatomy.Shapes)
    {
        Transform3f place = Transform3f::FromMat4(grown * joints[shape.Joint]);
        for (int axis = 0; axis < 3; ++axis)
            place.Scale[axis] *= shape.UnitsPerMetre[axis];
        places.push_back(place);
    }
}
