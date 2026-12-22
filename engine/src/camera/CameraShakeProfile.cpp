#include <camera/CameraShakeProfile.h>

static_assert(DataTypeDefinition<CameraShakeProfile>::TypeName == kCameraShakeType);

namespace
{
bool Moves(const CameraShakeChannels& channels)
{
    return channels.Rotation != Vec3d::Zero() || channels.Translation != Vec3d::Zero();
}
} // namespace

std::string CameraShakeProfile::Finish(CameraShakeProfile& profile)
{
    if (Moves(profile.Noise) && profile.Frequency <= 0.0f)
        return "noise needs a frequency above zero";
    if (profile.Falloff.has_value() && profile.Falloff->Outer <= profile.Falloff->Inner)
        return "the falloff's inner distance is not below its outer one";
    return {};
}
