#include <render/MeshTint.h>

#include <math/Rgb9e5.h>
#include <render/PackedColor.h>

MeshTint MeshTint::Of(const Vec3d& color, float amount, float glow)
{
    return { .Covering = color * amount, .Coverage = amount, .Glow = color * glow };
}

MeshTint ScaledTint(const MeshTint& tint, float scale)
{
    return { .Covering = tint.Covering * scale, .Coverage = tint.Coverage * scale, .Glow = tint.Glow * scale };
}

MeshTint TintBetween(const MeshTint& from, const MeshTint& to, float t)
{
    return { .Covering = Vec3d::Lerp(from.Covering, to.Covering, t),
             .Coverage = from.Coverage + (to.Coverage - from.Coverage) * t,
             .Glow = Vec3d::Lerp(from.Glow, to.Glow, t) };
}

MeshTint TintOver(const MeshTint& upper, const MeshTint& lower)
{
    const float shownThrough = 1.0f - upper.Coverage;
    return { .Covering = upper.Covering + lower.Covering * shownThrough,
             .Coverage = upper.Coverage + lower.Coverage * shownThrough,
             .Glow = upper.Glow + lower.Glow };
}

PackedMeshTint Packed(const MeshTint& tint)
{
    return { .Covering = PackColor(tint.Covering, tint.Coverage), .Glow = EncodeRgb9e5(tint.Glow) };
}
