#pragma once

// Internal Jolt-side header: a pulley whose ends may be anything.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Constraints/ConstraintPart/IndependentAxisConstraintPart.h>
#include <Jolt/Physics/Constraints/PulleyConstraint.h>

// Stands in for JPH::PulleyConstraint, which is wrong unless both its bodies are dynamic
// (5.5.0): it weighs a kinematic one as if the solver moved it, and for a static one it
// solves with a lever arm it never set. The length has no minimum.
class PulleyJoint final : public JPH::TwoBodyConstraint
{
public:
    JPH_OVERRIDE_NEW_DELETE

    // Reads the points in the bodies' spaces, the ratio and the longest length.
    PulleyJoint(JPH::Body& a, JPH::Body& b, const JPH::PulleyConstraintSettings& settings);

    [[nodiscard]] float GetTotalLambda() const { return Rope.GetTotalLambda(); }

    JPH::EConstraintSubType GetSubType() const override { return JPH::EConstraintSubType::User1; }
    void NotifyShapeChanged(const JPH::BodyID& body, JPH::Vec3Arg centreMoved) override;
    void SetupVelocityConstraint(float stepSeconds) override;
    void ResetWarmStart() override;
    void WarmStartVelocityConstraint(float ratio) override;
    bool SolveVelocityConstraint(float stepSeconds) override;
    bool SolvePositionConstraint(float stepSeconds, float baumgarte) override;
    void SaveState(JPH::StateRecorder& stream) const override;
    void RestoreState(JPH::StateRecorder& stream) override;
    JPH::Ref<JPH::ConstraintSettings> GetConstraintSettings() const override;
    JPH::Mat44 GetConstraintToBody1Matrix() const override { return JPH::Mat44::sTranslation(FirstEnd.Anchor); }
    JPH::Mat44 GetConstraintToBody2Matrix() const override { return JPH::Mat44::sTranslation(SecondEnd.Anchor); }
#ifdef JPH_DEBUG_RENDERER
    void DrawConstraint(JPH::DebugRenderer*) const override {}
#endif

private:
    struct RopeEnd
    {
        JPH::Vec3 Anchor; // from the body's centre of mass
        JPH::RVec3 Over;
        JPH::Vec3 Arm = JPH::Vec3::sZero();
        // Away from the point it hangs over; kept while the two meet.
        JPH::Vec3 Away = -JPH::Vec3::sAxisY();

        float Measure(const JPH::Body& body);
    };

    float MeasureExcess();
    void Prepare();

    RopeEnd FirstEnd;
    RopeEnd SecondEnd;
    float Ratio;
    float Length;
    JPH::IndependentAxisConstraintPart Rope;
};
