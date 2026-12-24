#include <world/GravityFrame.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/transform/TransformComponents.h>

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <utility>

// NeedsRighting measures the tilt a snap took off by other sums, which come out as much as this apart. Without the room
// a body that a link carried whole would be righted.
constexpr float kTiltRounding = 4.8e-7f;
static_assert(kFrameTiltSnapCosine + kTiltRounding <= kUprightCosineTolerance);

namespace
{
    // Normalizing leaves a squared length this near to one. Normalizing that again would move its last bits,
    // so it counts as unit, and a canonical frame stays as it is.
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

    // In double, whose squares of any finite float neither vanish nor overflow, and with its terms paired so
    // that a frame stood on a world axis answers exactly that axis.
    Vec3d RotatedUp(const Quatf& q)
    {
        const double x = q.X, y = q.Y, z = q.Z, w = q.W;
        const double lengthSquared = (x * x + y * y) + (z * z + w * w);
        return Vec3d(static_cast<float>(2.0 * (x * y - w * z) / lengthSquared),
                     static_cast<float>(((w * w - x * x) + (y * y - z * z)) / lengthSquared),
                     static_cast<float>(2.0 * (y * z + w * x) / lengthSquared));
    }

    std::optional<Quatf> NearEighthTurn(const Quatf& aboutUp)
    {
        for (const Quatf& eighth : kEighthTurns)
        {
            const float sineOfHalfBetween = aboutUp.Y * eighth.W - aboutUp.W * eighth.Y;
            if (std::abs(sineOfHalfBetween) <= kFrameTurnSnapRadians / 2.0f)
                return eighth;
        }
        return std::nullopt;
    }

    // `aboutAxis` keeps up but for a tilt of rounding. The turn alone, its tilt taken off by the shortest way.
    Quatf TurnAlone(const Quatf& aboutAxis) { return Quatf{ 0.0f, aboutAxis.Y, 0.0f, aboutAxis.W }.Normalized(); }

    // `unit` with an up of rounding off a world axis put on it, then a turn of rounding off a multiple of 45
    // degrees put on that. The turn is judged as it will be stored, so a second pass decides as the first did.
    Quatf SnappedToWorldAxes(const Quatf& unit)
    {
        for (const WorldAxis& axis : kWorldAxes)
        {
            const Quatf toAxis = axis.FromUp.Conjugate();
            const Quatf aboutAxis = toAxis * unit;
            if (1.0f - RotatedUp(aboutAxis).Y > kFrameTiltSnapCosine)
                continue;
            const Quatf stood = RotatedUp(unit) == axis.Direction ? unit : axis.FromUp * TurnAlone(aboutAxis);
            const std::optional<Quatf> eighth = NearEighthTurn(toAxis * stood);
            return eighth ? axis.FromUp * *eighth : stood;
        }
        return unit;
    }

    // A rotation and its negative are one rotation: the first component that is not zero is made positive. W is
    // asked first, so that rounding next to the identity never picks the sign.
    Quatf WithCanonicalSign(const Quatf& q)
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
    if (!std::isfinite(lengthSquared) || lengthSquared < std::numeric_limits<float>::min())
        return std::nullopt;
    const bool unit = std::abs(lengthSquared - 1.0f) <= kUnitLengthRounding;
    const Quatf frame = WithCanonicalSign(SnappedToWorldAxes(unit ? rotation : rotation.Normalized()));
    // Adding zero makes -0 into +0.
    return Quatf{ frame.X + 0.0f, frame.Y + 0.0f, frame.Z + 0.0f, frame.W + 0.0f };
}

bool SameFrameBytes(const GravityFrame& a, const GravityFrame& b)
{
    return std::memcmp(&a, &b, sizeof(GravityFrame)) == 0;
}

bool FallsAsTheWorldDoes(const World& world, EntityId entity)
{
    const GravityFrame* frame = world.TryGetIfRegistered<GravityFrame>(entity);
    return frame == nullptr || FallsAsTheWorldDoes(*frame);
}

Quatf UnitRotationOf(const GravityFrame& frame)
{
    const Quatf& q = frame.Rotation;
    if (std::abs(q.LengthSquared() - 1.0f) <= kUnitLengthRounding)
        return q;
    const double x = q.X, y = q.Y, z = q.Z, w = q.W;
    const double length = std::sqrt(x * x + y * y + z * z + w * w);
    if (!(length > 0.0))
        return Quatf::Identity();
    return Quatf{ static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length),
                  static_cast<float>(w / length) };
}

Vec3d UpOf(const GravityFrame& frame)
{
    return FallsAsTheWorldDoes(frame) ? Vec3d::Up() : RotatedUp(frame.Rotation);
}

Vec3d UpOf(const World& world, EntityId entity) { return GravityOf(world, entity).Up; }

Gravity GravityIn(const Gravity& worldGravity, const GravityFrame& frame)
{
    return FallsAsTheWorldDoes(frame) ? worldGravity : Gravity{ .Up = UpOf(frame), .Strength = worldGravity.Strength };
}

Gravity GravityOf(const World& world, EntityId entity)
{
    const GravityFrame* frame = world.TryGetIfRegistered<GravityFrame>(entity);
    return frame != nullptr ? GravityIn(WorldGravityOf(world), *frame) : WorldGravityOf(world);
}

GravityFrame GravityFrameOf(const World& world, EntityId entity)
{
    const GravityFrame* frame = world.TryGetIfRegistered<GravityFrame>(entity);
    return frame != nullptr ? *frame : GravityFrame{};
}

Vec3d FrameToWorld(const GravityFrame& frame, const Vec3d& direction)
{
    return TurnsNothing(frame) ? direction : UnitRotationOf(frame).RotateVector(direction);
}

Quatf FrameToWorld(const GravityFrame& frame, const Quatf& rotation)
{
    return TurnsNothing(frame) ? rotation : UnitRotationOf(frame) * rotation;
}

Vec3d WorldToFrame(const GravityFrame& frame, const Vec3d& direction)
{
    return TurnsNothing(frame) ? direction : UnitRotationOf(frame).Conjugate().RotateVector(direction);
}

Quatf WorldToFrame(const GravityFrame& frame, const Quatf& rotation)
{
    return TurnsNothing(frame) ? rotation : UnitRotationOf(frame).Conjugate() * rotation;
}

Quatf TurnInFrame(const GravityFrame& frame, const Quatf& worldTurn)
{
    return TurnsNothing(frame) ? worldTurn : WorldToFrame(frame, worldTurn * UnitRotationOf(frame));
}

GravityFrame CarriedGravityFrame(const GravityFrame& frame, const Quatf& worldTurn)
{
    return { CanonicalGravityFrame(worldTurn * UnitRotationOf(frame)).value_or(frame.Rotation) };
}

Quatf StandingRotation(const GravityFrame& frame, float yaw)
{
    return FrameToWorld(frame, Quatf::FromAxisAngle(Vec3d::Up(), yaw));
}

float StandingYaw(const GravityFrame& frame, const Quatf& rotation)
{
    return YawOfDirection(WorldToFrame(frame, rotation.RotateVector(Vec3d::Forward())));
}

bool SetGravityFrame(World& world, EntityId entity, const Quatf& rotation, const GravityFrameCause& cause)
{
    const std::optional<Quatf> canonical = CanonicalGravityFrame(rotation);
    const GravityFrame* held = std::as_const(world).TryGetIfRegistered<GravityFrame>(entity);
    if (!canonical || held == nullptr)
        return false;
    const GravityFrame made{ *canonical };
    if (SameFrameBytes(*held, made))
        return true;
    RecordGravityFrameChange(world, entity, cause, UpOf(*held));
    *world.TryGet<GravityFrame>(entity) = made;
    return true;
}

void InheritGravityFrame(World& world, EntityId entity, EntityId maker)
{
    const GravityFrame frameOfMaker = GravityFrameOf(world, maker);
    GravityFrame* ownFrame = world.IsRegistered<GravityFrame>() ? world.TryGet<GravityFrame>(entity) : nullptr;
    // One from its prefab would pull it that way instead, so it is overwritten even for a maker who falls as the World
    // does. With none it falls so already.
    if (ownFrame != nullptr)
        *ownFrame = frameOfMaker;
    else if (!FallsAsTheWorldDoes(frameOfMaker))
        world.AddComponent<GravityFrame>(entity, frameOfMaker);
}

void EnsureGravityFrameForTilt(World& world, EntityId entity, const Quatf& worldTurn)
{
    if (!world.IsRegistered<GravityFrame>() || world.HasComponent<GravityFrame>(entity))
        return;
    const bool tilts = !FallsAsTheWorldDoes(CarriedGravityFrame(GravityFrame{}, worldTurn));
    if (tilts)
        world.AddComponent<GravityFrame>(entity, GravityFrame{});
}

bool SetGravityAndTurnBody(World& world, EntityId entity, const Quatf& rotation, const GravityFrameCause& cause)
{
    const GravityFrame before = GravityFrameOf(world, entity);
    if (!SetGravityFrame(world, entity, rotation, cause))
        return false;
    const GravityFrame after = GravityFrameOf(world, entity);
    const bool placedByParent = world.IsRegistered<Parent>() && world.HasComponent<Parent>(entity);
    if (placedByParent || SameFrameBytes(before, after))
        return true;
    if (LocalTransform* body = world.IsRegistered<LocalTransform>() ? world.TryGet<LocalTransform>(entity) : nullptr)
        body->Value.Rotation = FrameToWorld(after, WorldToFrame(before, body->Value.Rotation)).Normalized();
    return true;
}
