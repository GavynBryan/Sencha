#include "PulleyJoint.h"

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/StateRecorder.h>

#include <cfloat>

PulleyJoint::PulleyJoint(JPH::Body& a, JPH::Body& b, const JPH::PulleyConstraintSettings& settings)
    : JPH::TwoBodyConstraint(a, b, settings)
    , FirstEnd{ .Anchor = JPH::Vec3(settings.mBodyPoint1), .Over = settings.mFixedPoint1 }
    , SecondEnd{ .Anchor = JPH::Vec3(settings.mBodyPoint2), .Over = settings.mFixedPoint2 }
    , Ratio(settings.mRatio)
    , Length(settings.mMaxLength)
{
}

float PulleyJoint::RopeEnd::Measure(const JPH::Body& body)
{
    Arm = body.GetRotation() * Anchor;
    const JPH::Vec3 rope(body.GetCenterOfMassPosition() + Arm - Over);
    const float length = rope.Length();
    if (length > 0.0f)
        Away = rope / length;
    return length;
}

float PulleyJoint::MeasureExcess()
{
    const float first = FirstEnd.Measure(*mBody1);
    return first + Ratio * SecondEnd.Measure(*mBody2) - Length;
}

void PulleyJoint::Prepare()
{
    const auto prepare = [this](const JPH::Body& first, const JPH::Body& second) {
        Rope.CalculateConstraintProperties(first, second, FirstEnd.Arm, FirstEnd.Away, SecondEnd.Arm, SecondEnd.Away,
                                           Ratio);
    };
    if (mBody1->IsDynamic() && mBody2->IsDynamic())
    {
        prepare(*mBody1, *mBody2);
        return;
    }
    // The part sets an end's arm only for a body with a mass, and counts that mass. So the one
    // that has one stands in for both, and then the other is taken as the fixed thing it is.
    const JPH::Body& moving = mBody1->IsDynamic() ? *mBody1 : *mBody2;
    prepare(moving, moving);
    prepare(mBody1->IsDynamic() ? *mBody1 : JPH::Body::sFixedToWorld,
            mBody2->IsDynamic() ? *mBody2 : JPH::Body::sFixedToWorld);
}

void PulleyJoint::NotifyShapeChanged(const JPH::BodyID& body, JPH::Vec3Arg centreMoved)
{
    if (mBody1->GetID() == body)
        FirstEnd.Anchor -= centreMoved;
    else if (mBody2->GetID() == body)
        SecondEnd.Anchor -= centreMoved;
}

void PulleyJoint::SetupVelocityConstraint(float)
{
    if (MeasureExcess() >= 0.0f)
        Prepare();
    else
        Rope.Deactivate();
}

void PulleyJoint::ResetWarmStart()
{
    Rope.Deactivate();
}

void PulleyJoint::WarmStartVelocityConstraint(float ratio)
{
    Rope.WarmStart(*mBody1, *mBody2, FirstEnd.Away, SecondEnd.Away, Ratio, ratio);
}

bool PulleyJoint::SolveVelocityConstraint(float)
{
    return Rope.IsActive()
        && Rope.SolveVelocityConstraint(*mBody1, *mBody2, FirstEnd.Away, SecondEnd.Away, Ratio, -FLT_MAX, 0.0f);
}

bool PulleyJoint::SolvePositionConstraint(float, float baumgarte)
{
    const float excess = MeasureExcess();
    if (excess <= 0.0f)
        return false;
    Prepare();
    return Rope.SolvePositionConstraint(*mBody1, *mBody2, FirstEnd.Away, SecondEnd.Away, Ratio, excess, baumgarte);
}

void PulleyJoint::SaveState(JPH::StateRecorder& stream) const
{
    JPH::TwoBodyConstraint::SaveState(stream);
    Rope.SaveState(stream);
    stream.Write(FirstEnd.Away);
    stream.Write(SecondEnd.Away);
}

void PulleyJoint::RestoreState(JPH::StateRecorder& stream)
{
    JPH::TwoBodyConstraint::RestoreState(stream);
    Rope.RestoreState(stream);
    stream.Read(FirstEnd.Away);
    stream.Read(SecondEnd.Away);
}

JPH::Ref<JPH::ConstraintSettings> PulleyJoint::GetConstraintSettings() const
{
    auto* const settings = new JPH::PulleyConstraintSettings;
    ToConstraintSettings(*settings);
    settings->mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    settings->mBodyPoint1 = JPH::RVec3(FirstEnd.Anchor);
    settings->mFixedPoint1 = FirstEnd.Over;
    settings->mBodyPoint2 = JPH::RVec3(SecondEnd.Anchor);
    settings->mFixedPoint2 = SecondEnd.Over;
    settings->mRatio = Ratio;
    settings->mMaxLength = Length;
    return settings;
}
