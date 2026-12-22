#include "LinkContact.h"

#include "PhysicsWorldImpl.h"

#include <Jolt/Physics/Constraints/PointConstraint.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
// Metres. Nearer than this they touch: rounding leaves two that have just met a hair apart.
constexpr float kApart = 1.0e-3f;

// What an impulse along `turn` adds to the body's spin; none for one the solver does not move.
JPH::Vec3 SpinFrom(const JPH::Body& body, JPH::Vec3Arg turn)
{
    return body.IsDynamic()
        ? body.GetMotionProperties()->MultiplyWorldSpaceInverseInertiaByVector(body.GetRotation(), turn)
        : JPH::Vec3::sZero();
}
} // namespace

LinkContact::LinkContact(JPH::Body& first, JPH::Body& second, const JPH::PhysicsSystem& system)
    : JPH::TwoBodyConstraint(first, second, JPH::PointConstraintSettings{}) // only the defaults every kind has
    , System(system)
{
}

void LinkContact::Update(const LinkContactPatch& patch, JPH::RMat44Arg firstToSecond, float stepSeconds)
{
    const JPH::Vec3 lastTangents[2]{ Tangents[0], Tangents[1] };
    FirstToSecond = firstToSecond;
    Normal = patch.Normal;
    Tangents[0] = Normal.GetNormalizedPerpendicular();
    Tangents[1] = Normal.Cross(Tangents[0]);
    Friction = patch.Friction;
    Restitution = patch.Restitution;
    const float near = System.GetPhysicsSettings().mContactPointPreserveLambdaMaxDistSq;
    const JPH::StaticArray<Point, 4> last = Points;
    Points.clear();
    for (const LinkContactPatch::Point& at : patch.Points)
    {
        const auto* const same = std::find_if(last.begin(), last.end(), [&](const Point& point) {
            return point.At.OnFirst.IsClose(at.OnFirst, near);
        });
        Point point;
        point.At = at;
        if (same != last.end())
            TakeLastImpulses(point, *same, lastTangents);
        Points.push_back(point);
    }
    PrepareRows(stepSeconds);
}

void LinkContact::TakeLastImpulses(Point& point, const Point& last, const JPH::Vec3 (&lastTangents)[2]) const
{
    point.NormalImpulse = last.NormalImpulse;
    const JPH::Vec3 friction =
        last.FrictionImpulses[0] * lastTangents[0] + last.FrictionImpulses[1] * lastTangents[1];
    for (int i = 0; i < 2; ++i)
        point.FrictionImpulses[i] = friction.Dot(Tangents[i]);
}

float LinkContact::AppliedImpulse() const
{
    float sum = 0.0f;
    for (const Point& point : Points)
        sum += point.NormalImpulse;
    return sum;
}

bool LinkContact::Touched() const
{
    return std::any_of(Points.begin(), Points.end(),
                       [](const Point& point) { return point.Overlapped || point.NormalImpulse > 0.0f; });
}

void LinkContact::NotifyShapeChanged(const JPH::BodyID& body, JPH::Vec3Arg centreMoved)
{
    for (Point& point : Points)
        (mBody1->GetID() == body ? point.At.OnFirst : point.At.OnSecond) -= centreMoved;
}

JPH::Vec3 LinkContact::InFirstSpace(JPH::Vec3Arg direction) const
{
    return FirstToSecond.Multiply3x3Transposed(direction);
}

// Both are pushed at one place, half way between the two along the normal, so that no turn is made or lost.
// Two that are yet to meet may be apart across it as well: each is pushed at its own point, where they will.
LinkContact::Placement LinkContact::Measure(const LinkContactPatch::Point& at) const
{
    const JPH::Vec3 onFirst = FirstToSecond.Multiply3x3(mBody1->GetRotation() * at.OnFirst);
    const JPH::Vec3 onSecond = mBody2->GetRotation() * at.OnSecond;
    const JPH::Vec3 between(mBody2->GetCenterOfMassPosition() - FirstToSecond * mBody1->GetCenterOfMassPosition());
    const float gap = (between + onSecond - onFirst).Dot(Normal);
    const JPH::Vec3 half = 0.5f * gap * Normal;
    return { .At = { .First = InFirstSpace(onFirst + half), .Second = onSecond - half }, .Gap = gap };
}

void LinkContact::Row::Prepare(const LinkContact& contact, const Arms& arms, JPH::Vec3Arg direction)
{
    const JPH::Body& first = *contact.mBody1;
    const JPH::Body& second = *contact.mBody2;
    FirstDirection = -contact.InFirstSpace(direction);
    SecondDirection = direction;
    FirstTurn = arms.First.Cross(FirstDirection);
    SecondTurn = arms.Second.Cross(SecondDirection);
    FirstSpin = SpinFrom(first, FirstTurn);
    SecondSpin = SpinFrom(second, SecondTurn);
    EffectiveMass =
        1.0f / (InverseMass(first) + FirstSpin.Dot(FirstTurn) + InverseMass(second) + SecondSpin.Dot(SecondTurn));
}

float LinkContact::Row::PartingSpeed(const LinkContact& contact) const
{
    return FirstDirection.Dot(contact.mBody1->GetLinearVelocity()) + FirstTurn.Dot(contact.mBody1->GetAngularVelocity())
        + SecondDirection.Dot(contact.mBody2->GetLinearVelocity())
        + SecondTurn.Dot(contact.mBody2->GetAngularVelocity());
}

float LinkContact::Row::ImpulseTo(const LinkContact& contact, float speed) const
{
    return EffectiveMass * (speed - PartingSpeed(contact));
}

bool LinkContact::Row::Push(const LinkContact& contact, float impulse) const
{
    if (impulse == 0.0f)
        return false;
    const auto push = [impulse](JPH::Body& body, JPH::Vec3Arg direction, JPH::Vec3Arg spin) {
        if (!body.IsDynamic())
            return;
        body.GetMotionProperties()->AddLinearVelocityStep(impulse * InverseMass(body) * direction);
        body.GetMotionProperties()->AddAngularVelocityStep(impulse * spin);
    };
    push(*contact.mBody1, FirstDirection, FirstSpin);
    push(*contact.mBody2, SecondDirection, SecondSpin);
    return true;
}

void LinkContact::Row::MoveApart(const LinkContact& contact, float distance) const
{
    const float impulse = EffectiveMass * distance;
    const auto move = [impulse](JPH::Body& body, JPH::Vec3Arg direction, JPH::Vec3Arg spin) {
        if (!body.IsDynamic())
            return;
        body.AddPositionStep(impulse * InverseMass(body) * direction);
        body.AddRotationStep(impulse * spin);
    };
    move(*contact.mBody1, FirstDirection, FirstSpin);
    move(*contact.mBody2, SecondDirection, SecondSpin);
}

float LinkContact::PartingSpeedFromGravity(float stepSeconds) const
{
    const auto gained = [&](const JPH::Body& body) {
        return body.IsDynamic() ? System.GetGravity() * (body.GetMotionProperties()->GetGravityFactor() * stepSeconds)
                                : JPH::Vec3::sZero();
    };
    return Normal.Dot(gained(*mBody2)) - InFirstSpace(Normal).Dot(gained(*mBody1));
}

void LinkContact::PrepareRows(float stepSeconds)
{
    const float fromGravity = PartingSpeedFromGravity(stepSeconds);
    const float lastClosing = std::exchange(ClosingSpeedToBounce, 0.0f);
    JPH::Vec3 middle = JPH::Vec3::sZero();
    for (Point& point : Points)
    {
        const Placement placed = Measure(point.At);
        middle += placed.At.Second / static_cast<float>(Points.size());
        point.NormalRow.Prepare(*this, placed.At, Normal);
        for (int i = 0; i < 2; ++i)
            point.FrictionRows[i].Prepare(*this, placed.At, Tangents[i]);
        point.Overlapped = placed.Gap <= 0.0f;
        const float closing = std::max(-(point.NormalRow.PartingSpeed(*this) + fromGravity), lastClosing);
        if (placed.Gap > kApart)
            LetCloseGap(point, placed.Gap / stepSeconds, closing);
        else
            point.LeastPartingSpeed = BounceSpeed(closing, fromGravity) - std::max(placed.Gap, 0.0f) / stepSeconds;
    }
    Middle = mBody2->GetCenterOfMassPosition() + middle;
}

// They come together in this step and no further. What they would have bounced by waits for the next.
void LinkContact::LetCloseGap(Point& point, float closesGap, float closing)
{
    point.NormalImpulse = point.FrictionImpulses[0] = point.FrictionImpulses[1] = 0.0f;
    point.LeastPartingSpeed = -closesGap;
    if (closing > closesGap)
        ClosingSpeedToBounce = std::max(ClosingSpeedToBounce, closing);
}

// What gravity adds in the step it pulls at a contact that was there as the step began, and is not bounced back.
float LinkContact::BounceSpeed(float closing, float fromGravity) const
{
    return closing > System.GetPhysicsSettings().mMinVelocityForRestitution ? Restitution * (closing + fromGravity)
                                                                            : 0.0f;
}

void LinkContact::ResetWarmStart()
{
    for (Point& point : Points)
        point.NormalImpulse = point.FrictionImpulses[0] = point.FrictionImpulses[1] = 0.0f;
}

void LinkContact::WarmStartVelocityConstraint(float ratio)
{
    for (Point& point : Points)
    {
        for (int i = 0; i < 2; ++i)
        {
            point.FrictionImpulses[i] *= ratio;
            point.FrictionRows[i].Push(*this, point.FrictionImpulses[i]);
        }
        point.NormalImpulse *= ratio;
        point.NormalRow.Push(*this, point.NormalImpulse);
    }
}

// Friction first, by the load of the pass before, as the backend does: what is solved last holds best.
bool LinkContact::SolveVelocityConstraint(float)
{
    bool pushed = false;
    for (Point& point : Points)
        pushed |= SolveFriction(point);
    for (Point& point : Points)
    {
        const float before = point.NormalImpulse;
        point.NormalImpulse = std::max(before + point.NormalRow.ImpulseTo(*this, point.LeastPartingSpeed), 0.0f);
        pushed |= point.NormalRow.Push(*this, point.NormalImpulse - before);
    }
    return pushed;
}

bool LinkContact::SolveFriction(Point& point) const
{
    float wanted[2];
    for (int i = 0; i < 2; ++i)
        wanted[i] = point.FrictionImpulses[i] + point.FrictionRows[i].ImpulseTo(*this, 0.0f);
    const float most = Friction * point.NormalImpulse;
    const float asked = std::sqrt(wanted[0] * wanted[0] + wanted[1] * wanted[1]);
    const float share = asked > most ? most / asked : 1.0f;
    bool pushed = false;
    for (int i = 0; i < 2; ++i)
    {
        const float before = std::exchange(point.FrictionImpulses[i], share * wanted[i]);
        pushed |= point.FrictionRows[i].Push(*this, point.FrictionImpulses[i] - before);
    }
    return pushed;
}

bool LinkContact::SolvePositionConstraint(float, float baumgarte)
{
    const JPH::PhysicsSettings& settings = System.GetPhysicsSettings();
    bool moved = false;
    for (Point& point : Points)
    {
        const Placement placed = Measure(point.At);
        const float overlap = std::min(-placed.Gap - settings.mPenetrationSlop, settings.mMaxPenetrationDistance);
        if (overlap <= 0.0f)
            continue;
        point.NormalRow.Prepare(*this, placed.At, Normal);
        point.NormalRow.MoveApart(*this, baumgarte * overlap);
        moved = true;
    }
    return moved;
}

// Of a kind of its own, which nothing can make again from settings.
JPH::Ref<JPH::ConstraintSettings> LinkContact::GetConstraintSettings() const
{
    return nullptr;
}
