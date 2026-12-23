#include <world/GravityFrame.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>

#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
    // How far from one a squared length may be and still be a normalized quaternion's own rounding. Dividing
    // such a one again would move its last bits, and a canonical frame would not stay as it is.
    constexpr float kUnitLengthRounding = 1.0e-6f;

    constexpr float kHalfRoot = std::numbers::sqrt2_v<float> / 2.0f;
    constexpr float kSin22 = 0.382683432f;
    constexpr float kCos22 = 0.923879533f;

    struct WorldAxis
    {
        Vec3d Direction;
        // The shortest turn of world up onto it; onto its opposite, half a turn about X.
        Quatf FromUp;
    };

    constexpr std::array<WorldAxis, 6> kWorldAxes{ {
        { Vec3d(0.0f, 1.0f, 0.0f), Quatf{ 0.0f, 0.0f, 0.0f, 1.0f } },
        { Vec3d(0.0f, -1.0f, 0.0f), Quatf{ 1.0f, 0.0f, 0.0f, 0.0f } },
        { Vec3d(1.0f, 0.0f, 0.0f), Quatf{ 0.0f, 0.0f, -kHalfRoot, kHalfRoot } },
        { Vec3d(-1.0f, 0.0f, 0.0f), Quatf{ 0.0f, 0.0f, kHalfRoot, kHalfRoot } },
        { Vec3d(0.0f, 0.0f, 1.0f), Quatf{ kHalfRoot, 0.0f, 0.0f, kHalfRoot } },
        { Vec3d(0.0f, 0.0f, -1.0f), Quatf{ -kHalfRoot, 0.0f, 0.0f, kHalfRoot } },
    } };

    // Every multiple of 45 degrees about up, a whole turn on being the same rotation.
    constexpr std::array<Quatf, 8> kEighthTurns{
        Quatf{ 0.0f, 0.0f, 0.0f, 1.0f },
        Quatf{ 0.0f, kSin22, 0.0f, kCos22 },
        Quatf{ 0.0f, kHalfRoot, 0.0f, kHalfRoot },
        Quatf{ 0.0f, kCos22, 0.0f, kSin22 },
        Quatf{ 0.0f, 1.0f, 0.0f, 0.0f },
        Quatf{ 0.0f, kCos22, 0.0f, -kSin22 },
        Quatf{ 0.0f, kHalfRoot, 0.0f, -kHalfRoot },
        Quatf{ 0.0f, kSin22, 0.0f, -kCos22 },
    };

    // Terms are paired so that a frame CanonicalGravityFrame stood on a world axis answers exactly that axis.
    Vec3d UpOf(const Quatf& q)
    {
        const float lengthSquared = (q.X * q.X + q.Y * q.Y) + (q.Z * q.Z + q.W * q.W);
        return Vec3d(2.0f * (q.X * q.Y - q.W * q.Z) / lengthSquared,
                     ((q.W * q.W - q.X * q.X) + (q.Y * q.Y - q.Z * q.Z)) / lengthSquared,
                     2.0f * (q.Y * q.Z + q.W * q.X) / lengthSquared);
    }

    std::optional<Quatf> NearEighthTurn(const Quatf& aboutUp)
    {
        for (const Quatf& eighth : kEighthTurns)
        {
            const float sineOfHalfBetween = aboutUp.Y * eighth.W - aboutUp.W * eighth.Y;
            if (std::abs(sineOfHalfBetween) <= kGravityFrameRounding / 2.0f)
                return eighth;
        }
        return std::nullopt;
    }

    Quatf WithoutRounding(const Quatf& unit)
    {
        for (const WorldAxis& axis : kWorldAxes)
        {
            const Quatf fromAxis = axis.FromUp.Conjugate() * unit;
            if (!KeepsWorldUp(fromAxis))
                continue;
            if (const std::optional<Quatf> eighth = NearEighthTurn(fromAxis))
                return axis.FromUp * *eighth;
            if (UpOf(unit) == axis.Direction)
                return unit;
            // Without X and Z it is the shortest turn away that keeps up.
            return axis.FromUp * Quatf{ 0.0f, fromAxis.Y, 0.0f, fromAxis.W }.Normalized();
        }
        return unit;
    }

    // W is asked first, so that rounding next to the identity never picks the sign.
    Quatf WithItsSign(const Quatf& q)
    {
        for (const float component : { q.W, q.X, q.Y, q.Z })
            if (component != 0.0f)
                return component < 0.0f ? -q : q;
        return q;
    }
}

std::optional<Quatf> CanonicalGravityFrame(const Quatf& rotation)
{
    const float lengthSquared = rotation.LengthSquared();
    if (!std::isfinite(lengthSquared) || lengthSquared == 0.0f)
        return std::nullopt;
    const bool unit = std::abs(lengthSquared - 1.0f) <= kUnitLengthRounding;
    const Quatf frame = WithItsSign(WithoutRounding(unit ? rotation : rotation.Normalized()));
    // Zero added makes -0 into +0, which are equal but not the same bytes.
    return Quatf{ frame.X + 0.0f, frame.Y + 0.0f, frame.Z + 0.0f, frame.W + 0.0f };
}

Gravity GravityIn(const Gravity& world, const GravityFrame& frame)
{
    if (FallsAsTheWorldDoes(frame))
        return world;
    return Gravity{ .Up = UpOf(frame.Rotation), .Strength = world.Strength };
}

Gravity GravityOf(const World& world, EntityId entity)
{
    const GravityFrame* frame = world.TryGetIfRegistered<GravityFrame>(entity);
    return frame != nullptr ? GravityIn(GravityOf(world), *frame) : GravityOf(world);
}

bool SetGravityFrame(World& world, EntityId entity, const Quatf& rotation)
{
    const std::optional<Quatf> canonical = CanonicalGravityFrame(rotation);
    const GravityFrame* held = std::as_const(world).TryGetIfRegistered<GravityFrame>(entity);
    if (!canonical || held == nullptr)
        return false;
    if (held->Rotation != *canonical)
        world.TryGet<GravityFrame>(entity)->Rotation = *canonical;
    return true;
}
